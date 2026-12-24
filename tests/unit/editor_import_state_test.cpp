// Pins what tells the editor that a source may no longer be as it was imported
// (#150), on files made up for it: the asset index names the primary output
// that a source was cooked to, the one beside it before any other, and tells a
// new walk from new labels or a new picture; the files an import reads and
// those it made are told apart, and each of them shows, for a model as for a
// texture; what could make a cook that failed work shows too, and nothing else
// does; and the record of it is read back, or, when it is damaged, read as none
// with a Warning.

#include "editor_project_fixture.h"

#include <cstdint>
#include <filesystem>
#include <fstream>
#include <initializer_list>
#include <string>
#include <system_error>

#include "../cook_fixture.h"
#include "../environment.h"
#include "../test_harness.h"
#include "editor_asset_index.h"
#include "editor_import_state.h"
#include "engine/content/asset_sidecar.h"
#include "engine/core/logging.h"
#include "engine/core/project_data.h"

namespace {

namespace ed = engine::editor;
namespace fs = std::filesystem;
using engine::tests::asset_stamp_text;
using engine::tests::write_asset;
using engine::tests::write_file;

engine::tests::TestContext g_tests;

constexpr const char *kCrate = "assets/props/crate.gltf";
constexpr const char *kLamp = "assets/props/lamp.gltf";
constexpr const char *kStone = "assets/props/stone.png";
constexpr const char *kToon = "assets/looks/toon.surface";

/// The identity write_asset gives the crate.
engine::core::AssetGuid crate_guid() {
  engine::content::AssetSidecar sidecar{};
  static_cast<void>(engine::content::read_asset_sidecar(kCrate, &sidecar));
  return sidecar.guid;
}

/// Writes a cook of the crate to `folder`, which read the buffer beside the
/// crate and made a mesh alone.
bool write_cook(const std::string &folder) {
  const std::string text = asset_stamp_text(crate_guid(), {"crate.mesh"}) +
                           "DEP_HASH 0123456789abcdef crate.bin\n"
                           "OUTPUT 0123456789abcdef crate.mesh\n";
  return write_file(folder + "/crate.mesh", "mesh") &&
         write_file(folder + "/crate.mesh.cookstamp", text.c_str());
}

/// A crate that was cooked, a lamp and a surface that were not, and a texture
/// without a picture.
bool write_project() {
  return write_asset(kCrate, '1') &&
         write_file("assets/props/crate.bin", "b") && write_asset(kLamp, '2') &&
         write_asset(kStone, '3') && write_asset(kToon, '4') &&
         write_cook("assets/props") && write_file("packer", "packer") &&
         engine::tests::set_environment("ENGINE_ASSET_PACKER", "packer") &&
         ed::rebuild_asset_index();
}

/// The entry of the asset at `path`; one of no asset when it is not listed.
const ed::AssetIndexEntry &entry(const char *path) {
  static const ed::AssetIndexEntry none{};
  const ed::AssetIndexEntry *found = ed::asset_index_find(path);
  return (found != nullptr) ? *found : none;
}

/// The path of the primary output the index names for the source at `path`.
std::string primary_output(const char *path) {
  const ed::AssetIndexEntry *output =
      ed::asset_index_entry(entry(path).primaryOutput);
  return (output != nullptr) ? output->virtualPath : "";
}

void check_primary_output() {
  g_tests.check((primary_output(kCrate) == "assets/props/crate.mesh") &&
                    (entry(kLamp).primaryOutput == ed::kNoAssetEntry),
                "a model names the mesh it was cooked to, one never cooked "
                "none");
  // Listed before the crate's own, and after it.
  for (const char *folder : {"assets/another", "assets/zoo"}) {
    g_tests.check(write_cook(folder) && ed::rebuild_asset_index() &&
                      (primary_output(kCrate) == "assets/props/crate.mesh"),
                  "of two cooks the one beside the model counts");
  }
  std::error_code ec{};
  fs::remove("assets/props/crate.mesh", ec);
  g_tests.check(!ec && ed::rebuild_asset_index() &&
                    (entry(kCrate).primaryOutput == ed::kNoAssetEntry),
                "none does while that one is gone and its stamp is not");
  fs::remove("assets/props/crate.mesh.cookstamp", ec);
  g_tests.check(!ec && ed::rebuild_asset_index() &&
                    (primary_output(kCrate) == "assets/another/crate.mesh"),
                "and the first of them once the model has none beside it");
  fs::remove_all("assets/another", ec);
  fs::remove_all("assets/zoo", ec);
  g_tests.check(write_cook("assets/props") && ed::rebuild_asset_index(),
                "the cook is put back");
}

/// The number of the index a list of it is made from (AssetFilterCache).
std::uint64_t listed_generation() {
  ed::AssetFilterCache cache{};
  static_cast<void>(
      ed::refresh_asset_filter_cache(ed::AssetFilterState{}, &cache));
  return cache.appliedGeneration;
}

void check_walks() {
  const std::uint64_t walk = ed::asset_index_walk();
  const std::uint64_t generation = listed_generation();
  engine::content::AssetLabels labels{};
  static_cast<void>(engine::content::asset_labels_add(&labels, "old"));
  g_tests.check(ed::set_asset_index_labels(entry(kStone).osPath, labels) &&
                    (listed_generation() != generation) &&
                    (ed::asset_index_walk() == walk),
                "new labels are a change of the index, and no new walk");
  g_tests.check(ed::rebuild_asset_index() && (ed::asset_index_walk() != walk),
                "a rebuild is one, whether or not a file changed");
}

void check_picture_state() {
  const std::string picture = ed::asset_picture_path(entry(kStone).osPath);
  g_tests.check((fs::path(picture).generic_string() ==
                 "assets/props/.thumbnails/stone.png.png") &&
                    (entry(kStone).pictureState == 0U),
                "a texture without a picture has no state of one");
  const std::uint64_t walk = ed::asset_index_walk();
  const std::uint64_t generation = listed_generation();
  const std::string osPath = entry(kStone).osPath;
  g_tests.check(write_file(picture, "picture") &&
                    ed::renew_asset_index_picture(osPath.c_str()) &&
                    (entry(kStone).pictureState != 0U) &&
                    (entry(kStone).pictureState ==
                     ed::asset_picture_state(osPath.c_str())),
                "it has one as soon as the picture is there");
  const std::uint64_t first = entry(kStone).pictureState;
  g_tests.check(write_file(picture, "another picture") &&
                    ed::renew_asset_index_picture(osPath.c_str()) &&
                    (entry(kStone).pictureState != first) &&
                    (ed::asset_index_walk() == walk) &&
                    (listed_generation() == generation),
                "and another for another picture, which is no change of the "
                "index");
  g_tests.check(!ed::renew_asset_index_picture("assets/none.png"),
                "a file the index does not list has none");
}

ed::ImportFiles files_of(const char *path) {
  ed::ImportFilesReader reader{};
  return reader.files_of(entry(path), ed::imported_output(entry(path)));
}

enum class Shows { Nowhere, Read, Made };

/// Checks where a write of the file at `changed` shows in the files of the
/// import of the source at `path`, and that the same numbers come again.
void check_shows(const char *path, const char *changed, Shows expected,
                 const char *name) {
  const ed::ImportFiles before = files_of(path);
  static int written = 0;
  const std::string text(static_cast<std::size_t>(++written) + 40U, 'x');
  g_tests.check(before == files_of(path) && write_file(changed, text.c_str()),
                "nothing shows until something changes");
  const ed::ImportFiles after = files_of(path);
  g_tests.check(((after.read != before.read) == (expected == Shows::Read)) &&
                    ((after.made != before.made) == (expected == Shows::Made)),
                name);
}

void check_model_files() {
  g_tests.check(ed::imported_output(entry(kCrate)) ==
                    entry("assets/props/crate.mesh").osPath,
                "a model's last import is known by its mesh");
  check_shows(kCrate, kCrate, Shows::Read, "a model itself shows");
  check_shows(kCrate, "assets/props/crate.bin", Shows::Read,
              "so does the buffer it reads");
  check_shows(kCrate, "assets/props.meta", Shows::Read,
              "and the settings of its folder");
  check_shows(kCrate, "assets.meta", Shows::Read, "and of the one that is in");
  check_shows(kCrate, "packer", Shows::Read, "and what imports it");
  check_shows(kCrate, "assets/props/crate.mesh", Shows::Made,
              "what the cook made shows apart");
  check_shows(kCrate, "assets/props/other.txt", Shows::Nowhere,
              "and a file it has nothing to do with not at all");
  check_shows(kLamp, "assets/props/crate.bin", Shows::Nowhere,
              "nor does the buffer of another model");
  g_tests.check(ed::imported_output(entry(kLamp)).empty() &&
                    (files_of(kLamp).made == 0U),
                "a model that was not cooked made nothing");
  const ed::ImportFiles files = files_of(kCrate);
  g_tests.check(
      (ed::import_state(files) == ed::import_state(files_of(kCrate))) &&
          (ed::import_state({files.read + 1U, files.made}) !=
           ed::import_state(files)) &&
          (ed::import_state({files.read, files.made + 1U}) !=
           ed::import_state(files)) &&
          (ed::import_state({files.made, files.read}) !=
           ed::import_state(files)),
      "one number stands for both, in their order");
}

void check_own_settings() {
  const ed::ImportFiles before = files_of(kCrate);
  engine::content::AssetSidecar sidecar{};
  g_tests.check((engine::content::read_asset_sidecar(kCrate, &sidecar) !=
                 engine::content::SidecarReadResult::Unreadable),
                "the crate has a sidecar");
  sidecar.guid = engine::core::AssetGuid{1U, 1U};
  sidecar.hasMeshImport = true;
  sidecar.meshImport.scaleFactor = 2.0F;
  g_tests.check(engine::content::write_asset_sidecar(kCrate, sidecar) &&
                    (files_of(kCrate).read != before.read) &&
                    (files_of(kCrate).made == before.made),
                "a model's own settings show");
}

void check_texture_files() {
  g_tests.check(ed::imported_output(entry(kStone)).empty(),
                "a texture is cooked to nothing");
  check_shows(kStone, kStone, Shows::Read, "a texture itself shows");
  check_shows(kStone, "assets/props/.thumbnails/stone.png.png", Shows::Made,
              "so does its picture");
  check_shows(kStone, "assets/props/stone.png.meta", Shows::Nowhere,
              "its settings make no other picture");
  check_shows(kStone, "assets/props.meta", Shows::Nowhere,
              "nor do those of its folder");
}

/// What lies beside a model whose cook failed.
void check_files_beside() {
  const auto beside = [](const char *path) {
    ed::ImportFilesReader reader{};
    return reader.files_beside(entry(path));
  };
  const auto shows = [&beside](const char *file) {
    const std::uint64_t before = beside(kLamp);
    static int written = 0;
    const std::string text(static_cast<std::size_t>(++written) + 90U, 'y');
    return write_file(file, text.c_str()) && (beside(kLamp) != before);
  };
  g_tests.check(shows("assets/props/lamp.bin") &&
                    shows("assets/props/lamp.png") &&
                    shows("assets/props/part.gltf"),
                "a buffer, an image and another model may be what it needs");
  g_tests.check(shows("assets/props/generated.manifest"),
                "so may a generator's list, which kept it from cooking");
  g_tests.check(!shows("assets/props/lamp.mesh") &&
                    !shows("assets/props/lamp.mesh.cookstamp") &&
                    !shows("assets/props/lamp.gltf.meta") &&
                    !shows("assets/props/level.scene") &&
                    !shows("assets/props/.hidden") &&
                    !shows("assets/props/lamp.bin.new.12.3") &&
                    !shows("assets/looks/lamp.bin"),
                "what a cook makes, what is hidden or still being put in "
                "place, and another folder's files are not");
  g_tests.check((beside(kStone) == 0U) && (beside(kCrate) == beside(kLamp)),
                "a texture needs none, and two of one folder the same");
}

void check_tools() {
  ed::ImportFilesReader reader{};
  g_tests.check(reader.can_import(entry(kCrate)) &&
                    reader.can_import(entry(kStone)) &&
                    !reader.can_import(entry(kToon)),
                "a packer without a shader compiler imports all but surfaces");
  g_tests.check(
      engine::tests::set_environment("ENGINE_ASSET_PACKER", "none") &&
          !ed::ImportFilesReader{}.can_import(entry(kCrate)) &&
          !ed::ImportFilesReader{}.can_import(entry(kStone)) &&
          engine::tests::set_environment("ENGINE_ASSET_PACKER", "packer"),
      "without one nothing is");
}

/// Counts the log's warnings while it lives.
struct WarningCount final {
  int warnings = 0;

  WarningCount() {
    static_cast<void>(engine::core::log_register_sink(&count, this));
  }
  WarningCount(const WarningCount &) = delete;
  WarningCount &operator=(const WarningCount &) = delete;
  ~WarningCount() { engine::core::log_unregister_sink(&count, this); }

private:
  static void count(engine::core::LogLevel level, const char *, const char *,
                    void *userData) noexcept {
    if (level == engine::core::LogLevel::Warning) {
      ++static_cast<WarningCount *>(userData)->warnings;
    }
  }
};

void check_record() {
  const WarningCount count{};
  const ed::ImportRecord record = {{"assets/a b.png", 7U},
                                   {"assets/props/crate.gltf", ~0ULL}};
  ed::write_import_record(record);
  g_tests.check(ed::read_import_record().empty() && (count.warnings == 0),
                "without a project there is no record, and no word of it");

  char folder[1024] = {};
  g_tests.check(engine::core::set_project_data_root("assets") &&
                    engine::core::project_data_dir(folder, sizeof(folder)),
                "a project has a folder of its user's");
  const fs::path file = fs::path(folder) / "asset_imports.txt";
  std::error_code ec{};
  fs::remove_all(folder, ec);
  g_tests.check(ed::read_import_record().empty() && (count.warnings == 0),
                "its first session finds no record, without a word");
  ed::write_import_record(record);
  g_tests.check((ed::read_import_record() == record) && (count.warnings == 0),
                "and what it writes the next one reads");
  ed::write_import_record({});
  g_tests.check(ed::read_import_record().empty() && (count.warnings == 0),
                "a record of nothing is one too");

  int refused = 0;
  for (const char *text :
       {"engine.imports 2 0\n", "engine.imports 1 1\n", "",
        "engine.imports 1 1\n"
        "0000000000000007assets/a.png\n",
        "engine.imports 1 1\n"
        "000000000000000g assets/a.png\n",
        "engine.imports 1 1\n"
        "0000000000000007 \n",
        "engine.imports 1 2\n"
        "0000000000000007 assets/a.png\n0000000000000008 assets/a.png\n"}) {
    std::ofstream(file, std::ios::binary) << text;
    g_tests.check(ed::read_import_record().empty() &&
                      (count.warnings == ++refused),
                  "a damaged one is read as none, with a Warning");
  }
  fs::remove_all(folder, ec);
  engine::core::clear_project_data_root();
}

} // namespace

int main() {
  static_cast<void>(engine::core::initialize_logging());
  {
    engine::tests::ScratchProject project("engine_import_state_test_wd");
    if (!project.ready() || !write_project()) {
      g_tests.fail("write the project");
      return g_tests.finish("editor_import_state");
    }
    check_primary_output();
    check_walks();
    check_picture_state();
    check_texture_files();
    check_model_files();
    check_files_beside();
    check_tools();
    check_own_settings();
    check_record();
    static_cast<void>(
        engine::tests::set_environment("ENGINE_ASSET_PACKER", ""));
    ed::asset_index_reset();
  }
  engine::core::shutdown_logging();
  return g_tests.finish("editor_import_state");
}
