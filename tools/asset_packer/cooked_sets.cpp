// Implements the reading of a source's cooked sets, declared in cooked_sets.h,
// from its folder's cook stamps and the sidecars of the sources beside it.

#include "cooked_sets.h"

#include <algorithm>
#include <cstring>
#include <iterator>
#include <system_error>
#include <utility>

#include "engine/content/asset_provenance.h"
#include "engine/content/asset_type_table.h"
#include "engine/content/cook_contract.h"
#include "engine/content/cook_stamp_names.h"

namespace engine::tools {
namespace {

namespace fs = std::filesystem;

/// The output whose cook stamp is at `stamp`.
std::string stamped_output(const fs::path &stamp) {
  std::string output = stamp.string();
  output.resize(output.size() - std::strlen(content::kCookStampSuffix));
  return output;
}

/// Whether `output` was cooked from another source beside `from` that has the
/// same identity, `guid`: it is named after that one, and not after `from`.
/// Either part of "<stem>.<sub-name>" may hold a dot, so each is tried.
bool is_a_twins(const fs::path &from, const core::AssetGuid &guid,
                const std::string &output) {
  const std::string name = fs::path(output).filename().string();
  if (!content::cooked_sub_name(from.stem().string(), name).empty()) {
    return false;
  }
  for (std::size_t dot = name.find('.'); dot != std::string::npos;
       dot = name.find('.', dot + 1U)) {
    const fs::path twin =
        from.parent_path() / (name.substr(0U, dot) + from.extension().string());
    std::error_code ec{};
    core::AssetGuid its{};
    if (fs::is_regular_file(twin, ec) &&
        (sidecar_guid(twin, &its) == content::SidecarReadResult::Ok) &&
        (its == guid)) {
      return true;
    }
  }
  return false;
}

/// Reads the set whose stamp, a cook of `source`, is at `stamp`; false when the
/// stamp is not one this packer reads.
bool read_set(const CookSource &source, const fs::path &stamp, CookedSet *set) {
  set->stamp = stamp;
  set->output = stamped_output(stamp);
  if (!read_stamp_files(stamp, &set->files)) {
    return false;
  }
  set->renamed = content::read_stamped_names(set->output).renamed();
  set->loose = !is_a_cooks_stamp(stamp, set->files);
  if (!set->loose) {
    set->stem = cooked_outputs_stem(source, set->output.c_str());
    std::uint64_t localId = 0ULL;
    if (recorded_local_id(set->output.c_str(), &localId)) {
      set->primary = localId;
    }
  }
  return true;
}

/// Whether `set` holds what another of `sets` does under the names its cook
/// gave it.
bool is_a_copy(const CookedSet &set, const std::vector<CookedSet> &sets) {
  return set.renamed &&
         std::any_of(sets.begin(), sets.end(), [&set](const CookedSet &other) {
           return !other.renamed && !other.loose &&
                  (other.primary == set.primary);
         });
}

} // namespace

bool read_stamp_files(const fs::path &stampPath, StampFiles *out) {
  std::uint64_t sourceHash = 0ULL;
  return read_cook_stamp(stamped_output(stampPath).c_str(), &sourceHash,
                         &out->dependencies, nullptr, nullptr, &out->outputs,
                         nullptr, nullptr);
}

bool is_a_cooks_stamp(const fs::path &stampPath, const StampFiles &named) {
  const std::string beside = normalized_os_path(stamped_output(stampPath));
  return std::any_of(named.outputs.begin(), named.outputs.end(),
                     [&beside](const OutputRecord &listed) {
                       return normalized_os_path(listed.path) == beside;
                     });
}

bool has_suffix(const fs::path &path, const char *suffix) {
  const std::string name = path.filename().string();
  const std::size_t length = std::strlen(suffix);
  return (name.size() > length) &&
         (name.compare(name.size() - length, length, suffix) == 0);
}

std::vector<fs::path> stamps_in(const fs::path &directory) {
  std::vector<fs::path> stamps{};
  std::error_code ec{};
  for (fs::directory_iterator it(directory, ec), end; !ec && (it != end);
       it.increment(ec)) {
    if (has_suffix(it->path(), content::kCookStampSuffix)) {
      stamps.push_back(it->path());
    }
  }
  return stamps;
}

content::SidecarReadResult sidecar_guid(const fs::path &from,
                                        core::AssetGuid *guid) {
  content::AssetSidecar sidecar{};
  const content::SidecarReadResult read =
      content::read_asset_sidecar(from.string().c_str(), &sidecar);
  *guid = (read == content::SidecarReadResult::Ok) ? sidecar.guid
                                                   : content::kNilAssetGuid;
  return read;
}

const Importer *source_importer(const fs::path &source) {
  const content::AssetClassification type =
      content::classify_asset_path(source.string().c_str());
  return type.source ? find_importer(type.tag) : nullptr;
}

std::vector<fs::path> source_stamps(const fs::path &source,
                                    const core::AssetGuid &guid) {
  const Importer *importer = source_importer(source);
  fs::path folder = source.parent_path();
  if (importer != nullptr) {
    folder = (folder / importer->cookedFolder).lexically_normal();
  }
  std::vector<fs::path> stamps{};
  for (const fs::path &stamp : stamps_in(folder)) {
    if (content::cook_stamp_source(stamp.string().c_str()) == guid) {
      stamps.push_back(stamp);
    }
  }
  return stamps;
}

bool is_of_set(const CookedSet &set, const OutputRecord &file) {
  return !set.renamed || file.document || output_is_current(file, true);
}

bool read_cooked_sets(const fs::path &from, const core::AssetGuid &guid,
                      std::vector<CookedSet> *sets, std::string *refusal) {
  const std::string sourcePath = from.string();
  std::vector<CookedSet> found{};
  for (const fs::path &stamp : source_stamps(from, guid)) {
    if (is_a_twins(from, guid, stamped_output(stamp))) {
      continue;
    }
    CookedSet set{};
    if (!read_set(CookSource{sourcePath.c_str(), guid}, stamp, &set)) {
      *refusal = stamp.generic_string() +
                 " was written by another packer; reimport " +
                 from.generic_string() + " before moving it";
      return false;
    }
    found.push_back(std::move(set));
  }
  std::copy_if(
      found.begin(), found.end(), std::back_inserter(*sets),
      [&found](const CookedSet &set) { return !is_a_copy(set, found); });
  return true;
}

} // namespace engine::tools
