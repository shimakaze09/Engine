// Verifies the import inspector's Contents lookup and import_contents
// against a catalog the editor asset service publishes, a source sidecar
// naming the source's identity, and the .cookmeta of its catalogued
// primary output, all written here:
// - a source whose primary's .cookmeta records contents lists them, read
//   through the sidecar's identity and the catalog, not the file name;
// - a source with no sidecar, or none catalogued as its primary, is
//   Missing; a primary .cookmeta with no record is NotRecorded;
// - import_contents prints a line a primitive and the model prefab and
//   returns how many it listed, for a source named by its path in the
//   project or from the working directory (#1615); for no record it notes
//   why and returns 0; a path leaving the project, and a source never
//   cooked, are refused.

#include "editor_import_contents.h"

#include <cstdio>
#include <cstring>
#include <filesystem>
#include <memory>
#include <new>
#include <string>
#include <system_error>

#include "engine/content/asset_catalog.h"
#include "engine/content/asset_identity.h"
#include "engine/core/console.h"
#include "engine/core/logging.h"
#include "engine/core/vfs.h"
#include "engine/runtime/editor_asset_service.h"
#include "engine/runtime/service_registry.h"

#include "../test_harness.h"

namespace {

namespace content = engine::content;
namespace ed = engine::editor;
using State = content::SourceContents::State;

engine::tests::TestContext g_tests;

constexpr const char *kDir = "import_contents_test";
constexpr const char *kHeroGuid = "5d1e8a40-6b0f-4c3a-9f6e-2d7b5c1e2a57";
constexpr const char *kPlainGuid = "7a2c9e10-3b4d-4e5f-8a6b-9c0d1e2f3a4b";
constexpr const char *kUncookedGuid = "1f2e3d4c-5b6a-4978-8a9b-0c1d2e3f4a5b";

bool write_file(const std::string &path, const std::string &text) {
  FILE *file = nullptr;
#ifdef _WIN32
  if ((fopen_s(&file, path.c_str(), "wb") != 0) || (file == nullptr)) {
    return false;
  }
#else
  file = std::fopen(path.c_str(), "wb");
  if (file == nullptr) {
    return false;
  }
#endif
  const bool ok =
      std::fwrite(text.data(), 1U, text.size(), file) == text.size();
  return (std::fclose(file) == 0) && ok;
}

std::string in_dir(const char *name) { return std::string(kDir) + "/" + name; }

/// Writes `name`'s sidecar naming `guid`.
bool write_source(const char *name, const char *guid) {
  return write_file(in_dir(name), "{}") &&
         write_file(in_dir(name) + ".meta",
                    std::string("{\"schemaVersion\":1,\"guid\":\"") + guid +
                        "\"}\n");
}

/// Catalogues `cooked` (under the "contents" mount) as `guid`'s primary,
/// under the id a cook stamp gives a glTF's "<stem>.mesh": the local id of
/// the sub-name "mesh", as the mount walk records it.
bool catalogue(content::AssetCatalog *catalog, content::AssetId id,
               const char *guid, const char *cooked) {
  content::AssetMetadata record{};
  record.assetId = id;
  record.typeTag = content::AssetTypeTag::Mesh;
  record.ref.localId = content::asset_local_id("mesh");
  content::write_metadata_path(&record.filePath,
                               (std::string("contents/") + cooked).c_str());
  return content::parse_asset_guid(guid, &record.ref.guid) &&
         content::register_asset_metadata(catalog, record);
}

bool set_up(content::AssetCatalog *catalog) {
  const std::string record =
      "{\"schemaVersion\":2,\"sourceContents\":["
      "{\"mesh\":0,\"name\":\"Body\",\"primitive\":0,\"material\":\"Skin\","
      "\"output\":\"hero.mesh\"},"
      "{\"mesh\":0,\"name\":\"Body\",\"primitive\":1,\"material\":\"Hair\","
      "\"notImported\":\"not selected\"}],"
      "\"modelPrefab\":\"hero.prefab\"}";
  return write_source("hero.gltf", kHeroGuid) &&
         write_source("plain.gltf", kPlainGuid) &&
         write_source("uncooked.gltf", kUncookedGuid) &&
         write_file(in_dir("hero.mesh.cookmeta"), record) &&
         write_file(in_dir("plain.mesh.cookmeta"), "{\"schemaVersion\":2}") &&
         catalogue(catalog, 8101U, kHeroGuid, "hero.mesh") &&
         catalogue(catalog, 8102U, kPlainGuid, "plain.mesh");
}

void check_lookup() {
  const content::SourceContents *hero =
      ed::source_contents_for_asset(in_dir("hero.gltf").c_str());
  g_tests.check((hero != nullptr) && (hero->state == State::Valid) &&
                    (hero->count == 2U) &&
                    (std::strcmp(hero->entries[0].output, "hero.mesh") == 0) &&
                    (std::strcmp(hero->entries[1].notImported,
                                 "not selected") == 0) &&
                    (std::strcmp(hero->modelPrefab, "hero.prefab") == 0),
                "a source lists what its primary's cook recorded");
  g_tests.check(ed::source_contents_for_asset(in_dir("plain.gltf").c_str())
                        ->state == State::NotRecorded,
                "a primary .cookmeta with no record is NotRecorded");
  g_tests.check(ed::source_contents_for_asset(in_dir("uncooked.gltf").c_str())
                        ->state == State::Missing,
                "a source with nothing catalogued as its primary is Missing");
  g_tests.check(ed::source_contents_for_asset(in_dir("absent.gltf").c_str())
                        ->state == State::Missing,
                "a source with no sidecar is Missing");
}

engine::core::ConsoleResult run(const std::string &line) {
  engine::core::ConsoleResult result{};
  static_cast<void>(engine::core::console_execute(line.c_str(), &result));
  return result;
}

/// Whether a console line printed since `from` contains `text`.
bool printed_since(std::size_t from, const char *text) {
  char line[600] = {};
  for (std::size_t index = from;
       index < engine::core::console_output_line_count(); ++index) {
    if (engine::core::console_get_output_line(index, line, sizeof(line)) &&
        (std::strstr(line, text) != nullptr)) {
      return true;
    }
  }
  return false;
}

void check_command() {
  std::size_t from = engine::core::console_output_line_count();
  const engine::core::ConsoleResult listed =
      run("import_contents " + in_dir("hero.gltf"));
  g_tests.check(listed.ok && (listed.integer == 2),
                "import_contents returns how many primitives it listed");
  g_tests.check(
      printed_since(from, "mesh 0 'Body' primitive 0 (material 'Skin'): "
                          "hero.mesh") &&
          printed_since(from, "primitive 1 (material 'Hair'): not imported: "
                              "not selected") &&
          printed_since(from, "model prefab: hero.prefab"),
      "it prints a line a primitive and the model prefab");
  const engine::core::ConsoleResult byProjectPath =
      run("import_contents assets/hero.gltf");
  g_tests.check(byProjectPath.ok && (byProjectPath.integer == 2),
                "it finds a source by its path in the project, whatever "
                "folder it runs in");
  from = engine::core::console_output_line_count();
  const engine::core::ConsoleResult plain =
      run("import_contents " + in_dir("plain.gltf"));
  g_tests.check(plain.ok && (plain.integer == 0) &&
                    printed_since(from, "No contents recorded"),
                "a source with no record notes why and lists nothing");
  g_tests.check(!run("import_contents ../" + in_dir("hero.gltf")).ok &&
                    !run("import_contents " + in_dir("uncooked.gltf")).ok,
                "a path leaving the project, and a source never cooked, are "
                "refused");
}

} // namespace

int main() {
  std::error_code ec{};
  std::filesystem::remove_all(kDir, ec);
  std::filesystem::create_directories(kDir, ec);
  std::unique_ptr<content::AssetCatalog> catalog(
      new (std::nothrow) content::AssetCatalog());
  const std::string mounted =
      (std::filesystem::current_path(ec) / kDir).string();
  if (ec || (catalog == nullptr) || !engine::core::initialize_logging() ||
      !engine::core::initialize_vfs() || !engine::core::initialize_console() ||
      !engine::core::mount("contents", mounted.c_str()) ||
      !engine::core::mount("assets", mounted.c_str()) ||
      !set_up(catalog.get()) || !ed::register_import_contents_command()) {
    std::fprintf(stderr, "the fixture could not be set up\n");
    return 1;
  }
  engine::runtime::EngineAssetDatabaseService service{};
  service.catalog = catalog.get();
  engine::runtime::set_editor_asset_service(&service);
  check_lookup();
  check_command();
  engine::runtime::set_editor_asset_service(nullptr);
  engine::core::shutdown_console();
  engine::core::shutdown_vfs();
  engine::core::shutdown_logging();
  std::filesystem::remove_all(kDir, ec);
  return g_tests.finish("editor_import_contents");
}
