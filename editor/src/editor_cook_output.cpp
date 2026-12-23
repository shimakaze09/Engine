// Implements where a source's cook puts its primary output, declared in
// editor_cook_output.h, from the catalog, the type table and the stamp of
// whatever is there already.

#include "editor_cook_output.h"

#include <cstdio>
#include <cstring>

#include "editor_asset_index.h"
#include "editor_asset_packer.h"
#include "engine/content/asset_provenance.h"
#include "engine/content/asset_sidecar.h"
#include "engine/content/asset_type_table.h"
#include "engine/content/cook_contract.h"
#include "engine/content/cook_stamp_names.h"
#include "engine/core/string_util.h"
#include "engine/core/vfs.h"
#include "engine/engine.h"
#include "engine/renderer/shader_system.h"
#include "engine/runtime/editor_asset_service.h"

namespace engine::editor {

namespace {

/// Where a source never cooked before gets its primary output. False when it
/// has no extension or the result does not fit.
bool default_output(const char *sourcePath, char *out,
                    std::size_t size) noexcept {
  if (cook_compiles_shaders(sourcePath)) {
    return renderer::cooked_surface_index_path(sourcePath, out, size);
  }
  const char *suffix = cooked_output_suffix(sourcePath);
  const char *slash = std::strrchr(sourcePath, '/');
  const char *backslash = std::strrchr(sourcePath, '\\');
  if ((slash == nullptr) || ((backslash != nullptr) && (backslash > slash))) {
    slash = backslash;
  }
  const char *dot = std::strrchr(sourcePath, '.');
  if ((suffix == nullptr) || (dot == nullptr) ||
      ((slash != nullptr) && (dot < slash))) {
    return false;
  }
  const int written =
      std::snprintf(out, size, "%.*s%s", static_cast<int>(dot - sourcePath),
                    sourcePath, suffix);
  return (written > 0) && (static_cast<std::size_t>(written) < size);
}

/// Whether `a` and `b`, OS paths in any spelling, name one file of the
/// project.
bool same_file(const char *a, const char *b) noexcept {
  char first[kMaxAssetIndexPath] = {};
  char second[kMaxAssetIndexPath] = {};
  return asset_virtual_path(a, first, sizeof(first)) &&
         asset_virtual_path(b, second, sizeof(second)) &&
         (std::strcmp(first, second) == 0);
}

/// The path of the stamp of the cook that wrote `output`.
struct StampPath final {
  char text[kMaxAssetIndexPath + 16U] = {};
};

StampPath stamp_of(const char *output) noexcept {
  StampPath stamp{};
  std::snprintf(stamp.text, sizeof(stamp.text), "%s%s", output,
                content::kCookStampSuffix);
  return stamp;
}

/// The identity the assets beside `output` have by its stamp: that of the
/// source they were cooked from. Nil when the stamp gives none, as that of a
/// second cook of a source under another name.
core::AssetGuid cooked_from(const char *output) noexcept {
  const StampPath path = stamp_of(output);
  const char *stamp = path.text;
  content::ProvenanceIndex made{};
  const bool told =
      core::os_file_exists(stamp) &&
      content::index_cook_stamp(stamp, active_config().editorAssetRoot,
                                active_config().assetMount, &made) &&
      !made.entries.empty();
  return told ? made.entries.front().ref.guid : core::AssetGuid{};
}

/// Writes the output the catalog records for the source at `sourcePath`;
/// false, with `out` as it was, when there is none, it is gone, or it does not
/// fit.
bool recorded_output(const char *sourcePath, char *out,
                     std::size_t size) noexcept {
  char recorded[kMaxAssetIndexPath] = {};
  return runtime::editor_primary_output_os_path(sourcePath, recorded,
                                                sizeof(recorded)) &&
         core::os_file_exists(recorded) && (std::strlen(recorded) < size) &&
         core::copy_string_strict(out, size, recorded);
}

/// Whether a first cook of the source at `sourcePath` would write `output`.
bool cooks_first_to(const char *sourcePath, const char *output) noexcept {
  char first[kMaxAssetIndexPath] = {};
  return default_output(sourcePath, first, sizeof(first)) &&
         same_file(first, output);
}

/// Whether `output`, made under the identity of `source`, is what that one
/// cooks to. It is not when `source` has its own beside it: then `output`
/// is a copy.
bool is_output_of(const AssetIndexEntry &source, const char *output) noexcept {
  char own[kMaxAssetIndexPath] = {};
  if (cooks_first_to(source.osPath, output)) {
    return true;
  }
  const bool ownBeside = default_output(source.osPath, own, sizeof(own)) &&
                         (cooked_from(own) == source.guid);
  return !ownBeside && recorded_output(source.osPath, own, sizeof(own)) &&
         same_file(own, output);
}

/// The first source still in the project that has the identity `guid`, is not
/// the one at `sourcePath`, and that `counts` accepts; nullptr when there is
/// none, as for a nil `guid`.
template <typename Counts>
const AssetIndexEntry *other_source(const char *sourcePath,
                                    const core::AssetGuid &guid,
                                    Counts &&counts) noexcept {
  if (!core::asset_guid_is_valid(guid)) {
    return nullptr;
  }
  for (std::size_t i = 0U; i < asset_index_count(); ++i) {
    const AssetIndexEntry *entry = asset_index_entry(i);
    if ((entry->guid == guid) && core::os_file_exists(entry->osPath) &&
        !same_file(entry->osPath, sourcePath) && counts(*entry)) {
      return entry;
    }
  }
  return nullptr;
}

} // namespace

const char *cooked_output_suffix(const char *sourcePath) noexcept {
  const content::AssetClassification classification =
      content::classify_asset_path(sourcePath);
  const content::AssetTypeDescriptor &type =
      content::asset_type_descriptor(classification.tag);
  if (!classification.source ||
      (type.policy != content::AssetSourcePolicy::Cooked) ||
      (type.cookedSuffixCount == 0U)) {
    return nullptr;
  }
  return type.cookedSuffixes[0];
}

bool cook_output_path(const char *sourcePath, char *out, std::size_t size,
                      char *why, std::size_t whySize) noexcept {
  const bool fits = default_output(sourcePath, out, size);
  if (cook_compiles_shaders(sourcePath) && fits) {
    // Named after the whole name of its source, so no other's.
    return true;
  }
  content::AssetSidecar own{};
  static_cast<void>(content::read_asset_sidecar(sourcePath, &own));
  // With the identity claimed twice, only what lies beside this source and
  // was made under it is surely this one's. A set renamed since its cook is
  // not: it may have been copied, with this source, from the other's.
  const bool ownBeside = fits && (cooked_from(out) == own.guid) &&
                         !content::read_stamped_names(out).renamed();
  const AssetIndexEntry *twin = other_source(
      sourcePath, own.guid, [ownBeside, out](const AssetIndexEntry &other) {
        return !ownBeside || cooks_first_to(other.osPath, out);
      });
  if (twin != nullptr) {
    std::snprintf(why, whySize,
                  "its .meta gives it the identity of %s; delete the .meta of "
                  "the one that is a copy, then Refresh",
                  twin->virtualPath);
    return false;
  }
  if (ownBeside || recorded_output(sourcePath, out, size)) {
    return true;
  }
  if (!fits) {
    std::snprintf(why, whySize, "no output path fits for this source");
    return false;
  }
  const AssetIndexEntry *maker = other_source(
      sourcePath, cooked_from(out),
      [out](const AssetIndexEntry &other) { return is_output_of(other, out); });
  if (maker == nullptr) {
    return true;
  }
  char project[kMaxAssetIndexPath] = {};
  std::snprintf(
      why, whySize, "%s is already made from %s; rename one of the two sources",
      asset_virtual_path(out, project, sizeof(project)) ? project : out,
      maker->virtualPath);
  return false;
}

bool cooked_from_another(const char *output,
                         const core::AssetGuid &source) noexcept {
  const core::AssetGuid maker =
      content::cook_stamp_source(stamp_of(output).text);
  return core::asset_guid_is_valid(maker) &&
         core::asset_guid_is_valid(source) && !(maker == source);
}

} // namespace engine::editor
