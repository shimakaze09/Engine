// Implements how the open project's asset folder is taken in, declared in
// project_assets.h, from content's steps: identification, the mount walk or
// one cook's outputs, and the index of references.

#include "engine/runtime/project_assets.h"

#include <algorithm>
#include <cstdio>
#include <string>
#include <vector>

#include "engine/content/asset_catalog.h"
#include "engine/content/asset_provenance.h"
#include "engine/content/asset_references.h"
#include "engine/content/known_identities.h"
#include "engine/core/atomic_file.h"
#include "engine/core/logging.h"
#include "engine/core/project_data.h"
#include "engine/engine_config.h"
#include "engine/renderer/shader_system.h"

namespace engine::runtime {

namespace {

constexpr const char *kChannel = "assets";

/// Failures named one by one before the rest are only counted: a folder that
/// cannot be written to fails for every file in it.
constexpr std::size_t kMaxNamedFailures = 16U;

/// Where the project keeps which identity each of its files and folders had
/// when it was last taken in, below its per-user folder.
constexpr const char *kIdentitiesFile = "asset_identities.txt";

/// Identification with what is known of the project's identities, which it
/// keeps for the next time when they changed.
content::Identification identify_with_record(const char *assetRoot,
                                             const std::string &folder) {
  const std::string path = folder + "/" + kIdentitiesFile;
  const content::KnownIdentities before =
      content::read_known_identities(path.c_str());
  content::KnownIdentities known = before;
  content::Identification result = content::identify_assets(
      assetRoot, content::ExistingSidecars::Trust, &known);
  if ((known != before) &&
      (!core::create_directories_durably(folder.c_str()) ||
       !content::write_known_identities(path.c_str(), known))) {
    core::log_path_diagnostic(
        core::LogLevel::Warning, kChannel, path.c_str(),
        "could not be written, so copies made in this project from now on may "
        "not be told from their originals");
  }
  return result;
}

/// `copy` by its virtual paths in the project that `config` mounts.
content::IdentifiedCopy mounted(const content::IdentifiedCopy &copy,
                                const EngineConfig &config) {
  const std::string mount = std::string(config.assetMount) + "/";
  return content::IdentifiedCopy{mount + copy.path, mount + copy.original};
}

/// Says that copies were given identities of their own, naming the first.
void log_copies(const std::vector<content::IdentifiedCopy> &copies,
                const EngineConfig &config) {
  const content::IdentifiedCopy first = mounted(copies.front(), config);
  std::string message =
      "this copy of " + first.original + " has an identity of its own now";
  if (copies.size() > 1U) {
    message += " (" + std::to_string(copies.size()) + " copies in all)";
  }
  message += "; what uses the original still does";
  core::log_path_diagnostic(core::LogLevel::Info, kChannel, first.path.c_str(),
                            message.c_str());
}

/// Logs what identification did, silent when it had nothing to do.
void log_identification(const content::Identification &result,
                        const EngineConfig &config) {
  const std::size_t failed = result.failures.size();
  const std::size_t named = std::min(failed, kMaxNamedFailures);
  for (std::size_t i = 0U; i < named; ++i) {
    core::log_path_diagnostic(core::LogLevel::Error, kChannel,
                              result.failures[i].osPath.c_str(),
                              result.failures[i].why);
  }
  char message[160] = {};
  if (failed > named) {
    std::snprintf(message, sizeof(message),
                  "%zu more files or folders were given no identity",
                  failed - named);
    core::log_path_diagnostic(core::LogLevel::Error, kChannel, config.assetRoot,
                              message);
  }
  if (!result.copies.empty()) {
    log_copies(result.copies, config);
  }
  if (result.created > 0U) {
    std::snprintf(message, sizeof(message),
                  "found %zu new %s in the project; the .meta now beside %s "
                  "it for good",
                  result.created,
                  (result.created == 1U) ? "file or folder"
                                         : "files and folders",
                  (result.created == 1U) ? "it names" : "each names");
    core::log_message(core::LogLevel::Info, kChannel, message);
  }
}

/// Points what was loaded from each asset of `relocated` at the path its
/// record has now. The surfaces' programs are kept by path, so all of them
/// follow at once.
void relocate_loaded_assets(
    const content::AssetCatalog &catalog, renderer::AssetDatabase *database,
    const std::vector<content::RelocatedAsset> &relocated) {
  std::vector<renderer::ShaderSourceMove> surfaces{};
  for (const content::RelocatedAsset &asset : relocated) {
    const content::AssetMetadata *record =
        content::find_asset_metadata(&catalog, asset.id);
    if ((record != nullptr) &&
        (record->typeTag == content::AssetTypeTag::Surface)) {
      surfaces.push_back(
          renderer::ShaderSourceMove{asset.from.c_str(), asset.to.c_str()});
    } else {
      relocate_loaded_asset(catalog, database, asset.id, asset.from.c_str());
    }
  }
  // A path the shader system cannot hold is logged there.
  static_cast<void>(
      renderer::relocate_shader_sources(surfaces.data(), surfaces.size()));
}

/// Has what was loaded follow the records of `relocated`, then tells `moved`
/// of each that followed its file.
void follow_relocated(const content::AssetCatalog &catalog,
                      renderer::AssetDatabase *database,
                      const std::vector<content::RelocatedAsset> &relocated,
                      AssetMovedCallback moved, void *userData) {
  relocate_loaded_assets(catalog, database, relocated);
  for (const content::RelocatedAsset &asset : relocated) {
    if ((moved != nullptr) && !asset.replaced) {
      moved(AssetMove{asset.from.c_str(), asset.to.c_str(), {}, false},
            userData);
    }
  }
}

} // namespace

content::Identification
identify_project_assets(const EngineConfig &config) noexcept {
  char folder[1024] = {};
  content::Identification result =
      (core::project_data_named() &&
       core::project_data_dir(folder, sizeof(folder)))
          ? identify_with_record(config.assetRoot, folder)
          : content::identify_assets(config.assetRoot,
                                     content::ExistingSidecars::Trust);
  log_identification(result, config);
  return result;
}

AssetRefreshReport refresh_project_assets(content::AssetCatalog *catalog,
                                          renderer::AssetDatabase *database,
                                          const EngineConfig &config,
                                          AssetMovedCallback moved,
                                          void *userData) noexcept {
  AssetRefreshReport report{};
  if ((catalog == nullptr) || (config.assetRoot == nullptr) ||
      (config.assetRoot[0] == '\0')) {
    return report;
  }
  const content::Identification identified = identify_project_assets(config);
  report.identified = identified.created;
  for (const content::IdentifiedCopy &copy : identified.copies) {
    report.copies.push_back(mounted(copy, config));
  }
  report.failed = identified.failures.size();
  report.awaitingCook = identified.awaitingCook;
  report.beingWritten = identified.beingWritten;
  report.unread = identified.unread.size();
  report.signature = identified.signature;
  report.ok = identified.walked;

  std::vector<content::RelocatedAsset> relocated{};
  const content::MountRegistration walk = content::register_mounted_assets(
      catalog, config.assetMount, config.assetRoot,
      content::MountWalk{.identified = true, .relocated = &relocated});
  report.added = walk.registered;
  report.moved = walk.relocated;
  report.reidentified = walk.reidentified;
  follow_relocated(*catalog, database, relocated, moved, userData);
  // A document read before may name an asset that has a record only now.
  static_cast<void>(content::index_catalogued_documents(catalog));
  return report;
}

bool take_in_cook(content::AssetCatalog *catalog,
                  renderer::AssetDatabase *database, const EngineConfig &config,
                  const char *stampOsPath, AssetMovedCallback moved,
                  void *userData) noexcept {
  if (catalog == nullptr) {
    return false;
  }
  std::vector<content::RelocatedAsset> relocated{};
  const content::MountRegistration cook = content::register_cook_outputs(
      catalog, config.assetMount, config.assetRoot, stampOsPath, &relocated);
  follow_relocated(*catalog, database, relocated, moved, userData);
  content::index_cooked_documents(catalog,
                                  content::cook_stamp_source(stampOsPath));
  return cook.ok;
}

} // namespace engine::runtime
