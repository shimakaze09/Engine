// Implements what tells that a source may no longer be as it was imported,
// declared in editor_import_state.h.

#include "editor_import_state.h"

#include <cstring>
#include <initializer_list>
#include <optional>
#include <string_view>
#include <vector>

#include "editor_asset_index.h"
#include "editor_asset_packer.h"
#include "editor_reimport.h"
#include "engine/content/asset_sidecar.h"
#include "engine/content/asset_type_table.h"
#include "engine/content/content_signature.h"
#include "engine/content/cook_contract.h"
#include "engine/content/import_settings_resolve.h"
#include "engine/content/line_record.h"
#include "engine/core/atomic_file.h"
#include "engine/core/hash.h"
#include "engine/core/logging.h"
#include "engine/core/project_data.h"
#include "engine/renderer/shader_system.h"

namespace engine::editor {

namespace {

/// The record's title, its version included.
constexpr std::string_view kRecordTitle = "engine.imports 1";

/// Whether the cook of a source could read the file called `filename` beside
/// it: another source, a texture, a file of no type the engine knows, as a
/// glTF's .bin is, or the list of what a generator wrote, which may refuse it.
/// What a cook makes is none of these, nor is what one that is running has yet
/// to put in place.
bool cook_could_read(const char *filename) noexcept {
  if (std::strcmp(filename, content::kGeneratedManifestName) == 0) {
    return true;
  }
  if (is_hidden_from_index(filename) || core::is_staged_file(filename)) {
    return false;
  }
  const content::AssetClassification type =
      content::classify_asset_path(filename);
  return (type.tag == content::AssetTypeTag::Unknown) ||
         (type.tag == content::AssetTypeTag::Texture) ||
         is_reimportable(filename);
}

/// Where the open project keeps its record; "" when none is open that has a
/// per-user folder.
std::string record_path() {
  char folder[1024] = {};
  return (core::project_data_named() &&
          core::project_data_dir(folder, sizeof(folder)))
             ? std::string(folder) + "/asset_imports.txt"
             : std::string();
}

/// Reads "<state, 16 hex digits> <project path>" into `record`; false for any
/// other line.
bool take_source(const std::string &line, ImportRecord *record) {
  constexpr std::size_t kPathAt = core::kHexU64Digits + 1U;
  std::uint64_t state = 0U;
  return (line.size() > kPathAt) && (line[kPathAt - 1U] == ' ') &&
         core::parse_hex_u64(line.data(), core::kHexU64Digits, &state) &&
         record->emplace(line.substr(kPathAt), state).second;
}

/// What the record's `lines` say; nothing unless each is one source's.
std::optional<ImportRecord>
parse_record(const std::vector<std::string> &lines) {
  ImportRecord record{};
  for (const std::string &line : lines) {
    if (!take_source(line, &record)) {
      return std::nullopt;
    }
  }
  return record;
}

} // namespace

std::string imported_output(const AssetIndexEntry &source) {
  if (cook_compiles_shaders(source.osPath)) {
    char index[kMaxAssetIndexPath + 32U] = {};
    return renderer::cooked_surface_index_path(source.osPath, index,
                                               sizeof(index))
               ? std::string(index)
               : std::string();
  }
  const AssetIndexEntry *output = asset_index_entry(source.primaryOutput);
  return (output != nullptr) ? std::string(output->osPath) : std::string();
}

std::uint64_t made_by_import(const char *osPath, const std::string &output) {
  return can_picture(osPath)
             ? asset_picture_state(osPath)
             : content::cooked_files_signature(output.c_str()).made;
}

ImportFilesReader::ImportFilesReader() noexcept {
  if (find_packer_tools(&tools_)) {
    packer_ = content::file_signature(tools_.packer);
  }
}

bool ImportFilesReader::can_import(
    const AssetIndexEntry &source) const noexcept {
  return (tools_.packer[0] != '\0') && (!cook_compiles_shaders(source.osPath) ||
                                        tools_.can_compile_shaders());
}

ImportFiles ImportFilesReader::files_of(const AssetIndexEntry &source,
                                        const std::string &output) {
  const std::uint64_t own = content::file_signature(source.osPath);
  if (can_picture(source.osPath)) {
    return ImportFiles{own, made_by_import(source.osPath, output)};
  }
  const auto [settings, isNew] = settings_.try_emplace(source.folder, 0U);
  if (isNew) {
    settings->second = content::import_settings_signature(source.folder);
  }
  char sidecar[kMaxAssetIndexPath + 8U] = {};
  static_cast<void>(
      content::asset_sidecar_path(source.osPath, sidecar, sizeof(sidecar)));
  const content::CookedFiles cooked =
      content::cooked_files_signature(output.c_str());
  std::uint64_t read = core::kFnv1a64Offset;
  for (const std::uint64_t part : {own, content::file_signature(sidecar),
                                   settings->second, cooked.read, packer_}) {
    read = core::fnv1a_64_append_u64(read, part);
  }
  return ImportFiles{read, cooked.made};
}

std::uint64_t ImportFilesReader::files_beside(const AssetIndexEntry &source) {
  if (can_picture(source.osPath)) {
    return 0U;
  }
  const auto [folder, isNew] = beside_.try_emplace(source.folder, 0U);
  if (isNew) {
    folder->second =
        content::folder_files_signature(source.folder, &cook_could_read);
  }
  return folder->second;
}

std::uint64_t import_state(const ImportFiles &files) noexcept {
  return core::fnv1a_64_append_u64(
      core::fnv1a_64_append_u64(core::kFnv1a64Offset, files.read), files.made);
}

ImportRecord read_import_record() {
  const std::string path = record_path();
  if (path.empty()) {
    return {};
  }
  const std::optional<std::vector<std::string>> lines =
      content::read_line_record(path.c_str(), kRecordTitle);
  std::optional<ImportRecord> record =
      lines.has_value() ? parse_record(*lines) : std::nullopt;
  if (!record.has_value()) {
    core::log_path_diagnostic(core::LogLevel::Warning, "editor.import",
                              path.c_str(),
                              "does not read, so every asset is checked for "
                              "changes since its import");
    return {};
  }
  return *std::move(record);
}

void write_import_record(const ImportRecord &record) {
  const std::string path = record_path();
  if (path.empty()) {
    return;
  }
  std::vector<std::string> lines{};
  lines.reserve(record.size());
  for (const auto &[source, state] : record) {
    if (source.find('\n') == std::string::npos) {
      lines.push_back(std::string(core::hex_u64(state).text) + " " + source);
    }
  }
  const std::string folder = path.substr(0U, path.rfind('/'));
  if (!core::create_directories_durably(folder.c_str()) ||
      !content::write_line_record(path.c_str(), kRecordTitle, lines)) {
    core::log_path_diagnostic(core::LogLevel::Warning, "editor.import",
                              path.c_str(),
                              "could not be written, so every asset is checked "
                              "for changes when the project is next opened");
  }
}

} // namespace engine::editor
