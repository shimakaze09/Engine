// Pins how the editor takes in the open project's asset folder (#1637): a
// refresh gives new files their identities and records, reports what that
// changed in the folder's signature, and changes nothing when there is nothing
// to do; a file another program moved keeps its record and what was loaded
// from it, and the caller is told where it went, also for files that took one
// another's names; so do the outputs of a model that were renamed with it, or
// after it by its next cook; a document read before the asset it names arrived
// references it afterwards, and a deleted one nothing; what a cook wrote
// references what it names now; files that were copied in with the identity of
// others get their own, told by what was kept the last time, by an earlier
// session too, and said once, while without a name for the project, or a record
// that can be kept, they are only reported (#1649); files that cannot be
// given an identity are named, up to a limit; a folder that cannot be read is
// named once and leaves out itself; and without a project, or a folder to
// walk, nothing is touched.

#include <cstddef>
#include <cstdint>
#include <cstring>
#include <filesystem>
#include <fstream>
#include <initializer_list>
#include <memory>
#include <new>
#include <optional>
#include <string>
#include <system_error>

#include "../cook_fixture.h"
#include "../model_files.h"
#include "../test_harness.h"
#include "../unreadable_folder.h"
#include "engine/content/asset_catalog.h"
#include "engine/content/asset_identity.h"
#include "engine/content/asset_references.h"
#include "engine/content/asset_sidecar.h"
#include "engine/content/content_signature.h"
#include "engine/core/logging.h"
#include "engine/core/project_data.h"
#include "engine/core/vfs.h"
#include "engine/engine_config.h"
#include "engine/renderer/asset_database.h"
#include "engine/renderer/material_loader.h"
#include "engine/runtime/project_assets.h"

namespace {

namespace ct = engine::content;
namespace er = engine::renderer;
namespace fs = std::filesystem;
namespace rt = engine::runtime;

engine::tests::TestContext g_tests{};

constexpr const char *kProject = "project_assets_test_project";

/// Log lines of one kind the run has written.
struct LogCount final {
  const char *text = "";
  int lines = 0;
};

void count_lines(engine::core::LogLevel, const char *, const char *message,
                 void *userData) noexcept {
  LogCount &count = *static_cast<LogCount *>(userData);
  if (std::strstr(message, count.text) != nullptr) {
    ++count.lines;
  }
}

/// Counts the log lines holding `text` while it lives.
struct CountedLog final {
  LogCount count{};

  explicit CountedLog(const char *text) noexcept {
    count.text = text;
    static_cast<void>(engine::core::log_register_sink(&count_lines, &count));
  }
  CountedLog(const CountedLog &) = delete;
  CountedLog &operator=(const CountedLog &) = delete;
  ~CountedLog() { engine::core::log_unregister_sink(&count_lines, &count); }
};

/// An empty project, mounted at "assets", with a catalog of its own.
struct Project final {
  fs::path root{kProject};
  engine::EngineConfig config{};
  std::unique_ptr<ct::AssetCatalog> catalog{new (std::nothrow)
                                                ct::AssetCatalog()};

  Project() {
    std::error_code ec{};
    fs::remove_all(root, ec);
    fs::create_directories(root, ec);
    config.assetRoot = kProject;
    config.assetMount = "assets";
  }
  Project(const Project &) = delete;
  Project &operator=(const Project &) = delete;
  ~Project() {
    std::error_code ec{};
    fs::remove_all(root, ec);
  }

  bool write(const char *relative, const std::string &text) const {
    std::error_code ec{};
    fs::create_directories((root / relative).parent_path(), ec);
    std::ofstream out(root / relative, std::ios::binary);
    out << text;
    return out.good();
  }

  /// Moves a file and its sidecar, as a file manager would.
  bool move(const char *from, const char *to) const {
    std::error_code ec{};
    fs::create_directories((root / to).parent_path(), ec);
    fs::rename(root / from, root / to, ec);
    if (ec) {
      return false;
    }
    fs::rename((root / from).string() + ".meta", (root / to).string() + ".meta",
               ec);
    return !ec;
  }

  rt::AssetRefreshReport refresh(er::AssetDatabase *database = nullptr,
                                 rt::AssetMovedCallback moved = nullptr,
                                 void *userData = nullptr) const {
    return rt::refresh_project_assets(catalog.get(), database, config, moved,
                                      userData);
  }

  const ct::AssetMetadata *record(const char *virtualPath) const {
    return ct::find_asset_metadata_by_path(catalog.get(), virtualPath);
  }
};

void test_new_files_are_taken_in() {
  const Project project{};
  if ((project.catalog == nullptr) ||
      !project.write("textures/coin.png", "coin")) {
    g_tests.fail("a file could be copied into a project");
    return;
  }
  const std::optional<std::uint64_t> copied = ct::content_signature(kProject);
  const rt::AssetRefreshReport first = project.refresh();
  g_tests.check(
      copied.has_value() && (first.signature != 0U) &&
          (ct::content_signature(kProject) == *copied + first.signature),
      "the caller knows the folder's signature after it");
  g_tests.check(first.ok && (first.identified == 2U) && (first.added == 1U) &&
                    (first.failed == 0U) && (first.moved == 0U),
                "a texture and the folder it came in are new");
  const ct::AssetMetadata *coin = project.record("assets/textures/coin.png");
  g_tests.check((coin != nullptr) && ct::asset_ref_is_valid(coin->ref),
                "the texture can be referenced at once");

  const std::uint64_t generation = project.catalog->generation;
  const CountedLog log("in the project; the .meta");
  const rt::AssetRefreshReport again = project.refresh();
  g_tests.check(again.ok && (again.identified == 0U) && (again.added == 0U) &&
                    (again.moved == 0U) && (again.reidentified == 0U) &&
                    (again.signature == 0U) &&
                    (project.catalog->generation == generation) &&
                    (log.count.lines == 0),
                "a refresh with nothing new changes nothing and says nothing");
  g_tests.check(project.write("textures/gem.png", "gem") &&
                    (project.refresh().added == 1U) && (log.count.lines == 1),
                "the next new file is taken in too, and said once");
}

/// Every move a refresh told of.
struct MovesTold final {
  std::size_t count = 0U;
  std::string from{};
  std::string to{};
};

void note_move(const rt::AssetMove &move, void *userData) {
  MovesTold &told = *static_cast<MovesTold *>(userData);
  ++told.count;
  told.from = move.fromVirtualPath;
  told.to = move.toVirtualPath;
}

/// The path the loaded material `id` is kept under; "" when it is not loaded.
std::string loaded_path(const er::AssetDatabase &database, ct::AssetId id) {
  for (const er::MaterialAssetRecord &record : database.materialAssets) {
    if (record.id == id) {
      return record.sourcePath.data();
    }
  }
  return {};
}

void test_a_moved_file_takes_what_was_loaded_along() {
  const Project project{};
  const std::unique_ptr<er::AssetDatabase> database(new (std::nothrow)
                                                        er::AssetDatabase());
  if ((project.catalog == nullptr) || (database == nullptr) ||
      !project.write("looks/red.mat",
                     "{\"version\": 4, \"roughness\": 0.25}") ||
      !project.refresh(database.get()).ok) {
    g_tests.fail("a material could be taken into a project");
    return;
  }
  const auto loaded = er::load_material_asset(
      database.get(), project.catalog.get(), "assets/looks/red.mat");
  if (!loaded.has_value() || !project.move("looks/red.mat", "art/ruby.mat")) {
    g_tests.fail("the material could be loaded, then moved");
    return;
  }
  MovesTold told{};
  const rt::AssetRefreshReport report =
      project.refresh(database.get(), &note_move, &told);
  g_tests.check(report.ok && (report.moved == 1U) && (report.added == 0U) &&
                    (told.count == 1U) &&
                    (told.from == "assets/looks/red.mat") &&
                    (told.to == "assets/art/ruby.mat"),
                "a file moved and renamed outside is told of once");
  const ct::AssetMetadata *record = project.record("assets/art/ruby.mat");
  g_tests.check((record != nullptr) && (record->assetId == *loaded),
                "its record is at the new path, under the same id");
  g_tests.check(loaded_path(*database, *loaded) == "assets/art/ruby.mat",
                "and so is what was loaded from it");

  // Reloading by the new path reads the file there into the entry the
  // material had: nothing that draws with it has to find it again.
  const bool edited =
      project.write("art/ruby.mat", "{\"version\": 4, \"roughness\": 0.75}");
  const auto reloaded = er::reload_material_asset(
      database.get(), project.catalog.get(), "assets/art/ruby.mat");
  const er::Material *params =
      er::find_material_params(database.get(), *loaded);
  g_tests.check(edited && reloaded.has_value() && (*reloaded == *loaded) &&
                    (params != nullptr) && (params->roughness == 0.75F),
                "which reloads from the file there");
}

/// Two loaded materials take each other's names, and a third the place of one
/// that is deleted.
void test_files_that_take_anothers_name() {
  const Project project{};
  const std::unique_ptr<er::AssetDatabase> database(new (std::nothrow)
                                                        er::AssetDatabase());
  bool ready = (project.catalog != nullptr) && (database != nullptr);
  for (const char *name :
       {"looks/red.mat", "looks/blue.mat", "looks/old.mat", "looks/new.mat"}) {
    ready = ready && project.write(name, "{\"version\": 4}");
  }
  ready = ready && project.refresh(database.get()).ok;
  ct::AssetId ids[4] = {};
  std::size_t count = 0U;
  for (const char *path : {"assets/looks/red.mat", "assets/looks/blue.mat",
                           "assets/looks/old.mat", "assets/looks/new.mat"}) {
    const auto loaded =
        er::load_material_asset(database.get(), project.catalog.get(), path);
    ready = ready && loaded.has_value();
    ids[count++] = loaded.has_value() ? *loaded : ct::kInvalidAssetId;
  }
  std::error_code ec{};
  ready = ready && project.move("looks/red.mat", "looks/aside.mat") &&
          project.move("looks/blue.mat", "looks/red.mat") &&
          project.move("looks/aside.mat", "looks/blue.mat") &&
          fs::remove(project.root / "looks" / "old.mat", ec) &&
          fs::remove(project.root / "looks" / "old.mat.meta", ec) &&
          project.move("looks/new.mat", "looks/old.mat");
  if (!ready) {
    g_tests.fail("four materials could be loaded, then renamed");
    return;
  }
  MovesTold told{};
  const rt::AssetRefreshReport report =
      project.refresh(database.get(), &note_move, &told);
  g_tests.check(report.ok && (report.moved == 3U) && (told.count == 3U),
                "each file that moved is told of, and not the deleted one");
  g_tests.check((loaded_path(*database, ids[0]) == "assets/looks/blue.mat") &&
                    (loaded_path(*database, ids[1]) == "assets/looks/red.mat"),
                "what was loaded from swapped files follows each to its own "
                "new name");
  g_tests.check((loaded_path(*database, ids[3]) == "assets/looks/old.mat") &&
                    (loaded_path(*database, ids[2]) == "assets/looks/old.mat~"),
                "and what was loaded from a deleted one does not become the "
                "file that took its name");
}

/// Puts a model hero.gltf in the project with the mesh and the material Skin
/// its cook made, takes them in and loads the material. Returns its id, or
/// kInvalidAssetId when that failed; `model` is set to the model's identity.
ct::AssetId load_cooked_material(const Project &project,
                                 er::AssetDatabase *database,
                                 ct::AssetGuid *model) {
  ct::AssetSidecar sidecar{};
  sidecar.guid = ct::generate_asset_guid();
  *model = sidecar.guid;
  if ((project.catalog == nullptr) || (database == nullptr) ||
      !project.write("hero.gltf", "{}") ||
      !ct::write_asset_sidecar((project.root / "hero.gltf").string().c_str(),
                               sidecar) ||
      !project.write("hero.mesh", "mesh") ||
      !project.write("hero.Skin.mat", "{\"version\": 4}") ||
      !project.write("hero.mesh.cookstamp",
                     engine::tests::asset_stamp_text(
                         *model, {"hero.mesh", "hero.Skin.mat"})) ||
      !project.refresh(database).ok) {
    return ct::kInvalidAssetId;
  }
  const auto loaded = er::load_material_asset(database, project.catalog.get(),
                                              "assets/hero.Skin.mat");
  return loaded.has_value() ? *loaded : ct::kInvalidAssetId;
}

/// Whether the project's record at `virtualPath` is that of the material
/// `loaded`, which is kept under that path too.
bool is_loaded_at(const Project &project, const er::AssetDatabase &database,
                  ct::AssetId loaded, const char *virtualPath) {
  const ct::AssetMetadata *record = project.record(virtualPath);
  return (record != nullptr) && (record->assetId == loaded) &&
         (loaded_path(database, loaded) == virtualPath);
}

/// A model renamed together with everything it was cooked to, whose stamp has
/// the names the files had.
void test_a_model_renamed_with_its_cook() {
  const Project project{};
  const std::unique_ptr<er::AssetDatabase> database(new (std::nothrow)
                                                        er::AssetDatabase());
  ct::AssetGuid model{};
  const ct::AssetId loaded =
      load_cooked_material(project, database.get(), &model);
  if ((loaded == ct::kInvalidAssetId) ||
      !engine::tests::rename_files_named_after(project.root, "hero",
                                               "knight")) {
    g_tests.fail("a cooked model's material could be loaded, then all of it "
                 "renamed");
    return;
  }
  MovesTold told{};
  const rt::AssetRefreshReport report =
      project.refresh(database.get(), &note_move, &told);
  g_tests.check(report.ok && (report.moved == 2U) &&
                    (report.awaitingCook == 0U) && (told.count == 2U),
                "each of its files is told of once");
  g_tests.check(
      is_loaded_at(project, *database, loaded, "assets/knight.Skin.mat"),
      "a loaded one has its new name too");
}

/// A model renamed alone: its next cook gives its name to what it was cooked
/// to.
void test_a_cook_takes_what_was_loaded_along() {
  const Project project{};
  const std::unique_ptr<er::AssetDatabase> database(new (std::nothrow)
                                                        er::AssetDatabase());
  ct::AssetGuid model{};
  const ct::AssetId loaded =
      load_cooked_material(project, database.get(), &model);
  if ((loaded == ct::kInvalidAssetId) ||
      !project.move("hero.gltf", "knight.gltf")) {
    g_tests.fail("a cooked model's material could be loaded, then the model "
                 "renamed");
    return;
  }
  MovesTold told{};
  g_tests.check(
      project.refresh(database.get(), &note_move, &told).ok &&
          (told.count == 0U) &&
          is_loaded_at(project, *database, loaded, "assets/hero.Skin.mat"),
      "what it was cooked to is where it was");

  const std::string stamp = (project.root / "knight.mesh.cookstamp").string();
  const bool cooked =
      engine::tests::rename_files_named_after(project.root, "hero", "knight") &&
      project.write("knight.mesh.cookstamp",
                    engine::tests::asset_stamp_text(
                        model, {"knight.mesh", "knight.Skin.mat"}));
  g_tests.check(cooked &&
                    rt::take_in_cook(project.catalog.get(), database.get(),
                                     project.config, stamp.c_str(), &note_move,
                                     &told) &&
                    (told.count == 2U),
                "once its cook renames that, each file is told of once");
  g_tests.check(
      is_loaded_at(project, *database, loaded, "assets/knight.Skin.mat"),
      "a loaded one has its new name too");
}

void test_an_unreadable_folder_is_named_once() {
  const Project project{};
  const engine::tests::UnreadableFolder deep(project.root, "gem.png");
  if (!deep.made) {
    return; // the system has none
  }
  if ((project.catalog == nullptr) ||
      !project.write("textures/coin.png", "coin")) {
    g_tests.fail("a file could be copied into the project beside it");
    return;
  }
  const CountedLog log("could not be read");
  const rt::AssetRefreshReport report = project.refresh();
  g_tests.check(report.ok && (report.unread == 1U) && (report.added == 1U) &&
                    (project.record("assets/textures/coin.png") != nullptr),
                "a folder that cannot be read leaves out only what is in it");
  g_tests.check(log.count.lines == 1, "and is named once");
}

void test_a_document_names_what_arrives_later() {
  const Project project{};
  ct::AssetSidecar parent{};
  parent.guid = ct::generate_asset_guid();
  char named[ct::kAssetRefTextLength + 1U] = {};
  if ((project.catalog == nullptr) ||
      !ct::format_asset_ref(ct::asset_ref_primary(parent.guid), named,
                            sizeof(named)) ||
      !project.write("looks/crate.mat", std::string("{\"version\": 4, "
                                                    "\"parent\": \"") +
                                            named + "\"}") ||
      !project.refresh().ok) {
    g_tests.fail("a material naming one that is not there could be taken in");
    return;
  }
  // The parent comes with the identity it had in the project it is from.
  if (!project.write("looks/base.mat", "{\"version\": 4}") ||
      !ct::write_asset_sidecar(
          (project.root / "looks" / "base.mat").string().c_str(), parent)) {
    g_tests.fail("the parent could be copied in with its sidecar");
    return;
  }
  const rt::AssetRefreshReport report = project.refresh();
  const ct::AssetMetadata *base = project.record("assets/looks/base.mat");
  const ct::AssetMetadata *crate = project.record("assets/looks/crate.mat");
  ct::AssetId referrers[2] = {};
  g_tests.check(
      report.ok && (report.added == 1U) && (report.identified == 0U) &&
          (base != nullptr) && (crate != nullptr) &&
          (ct::find_asset_referrers(project.catalog.get(), base->assetId,
                                    referrers, 2U) == 1U) &&
          (referrers[0] == crate->assetId),
      "a document read before the asset it names came references "
      "it once it is there");
}

void test_a_deleted_document_names_nothing() {
  const Project project{};
  ct::AssetSidecar parent{};
  parent.guid = ct::generate_asset_guid();
  char named[ct::kAssetRefTextLength + 1U] = {};
  if ((project.catalog == nullptr) ||
      !ct::format_asset_ref(ct::asset_ref_primary(parent.guid), named,
                            sizeof(named)) ||
      !project.write("looks/base.mat", "{\"version\": 4}") ||
      !ct::write_asset_sidecar(
          (project.root / "looks" / "base.mat").string().c_str(), parent) ||
      !project.write("looks/crate.mat", std::string("{\"version\": 4, "
                                                    "\"parent\": \"") +
                                            named + "\"}") ||
      !project.refresh().ok) {
    g_tests.fail("a material naming another could be taken in");
    return;
  }
  const ct::AssetMetadata *base = project.record("assets/looks/base.mat");
  const ct::AssetId id = (base != nullptr) ? base->assetId : 0U;
  g_tests.check(
      ct::find_asset_referrers(project.catalog.get(), id, nullptr, 0U) == 1U,
      "a material that names another refers to it");
  std::error_code ec{};
  const bool deleted =
      fs::remove(project.root / "looks" / "crate.mat", ec) &&
      fs::remove(project.root / "looks" / "crate.mat.meta", ec);
  const CountedLog log("the document could not be read");
  g_tests.check(deleted && project.refresh().ok &&
                    (ct::find_asset_referrers(project.catalog.get(), id,
                                              nullptr, 0U) == 0U) &&
                    (log.count.lines == 0),
                "once it is deleted it does not, and nothing is said of it");
}

/// Writes the stamp of a cook of `model` that made `outputs` beside the mesh
/// hero.mesh, and takes that cook in.
bool take_in_hero(const Project &project, const ct::AssetGuid &model,
                  std::initializer_list<const char *> outputs) {
  const std::string stamp = (project.root / "hero.mesh.cookstamp").string();
  return project.write("hero.mesh.cookstamp",
                       engine::tests::asset_stamp_text(model, outputs)) &&
         rt::take_in_cook(project.catalog.get(), nullptr, project.config,
                          stamp.c_str(), nullptr, nullptr);
}

/// A model whose next cook gives its material a parent, and whose one after
/// that makes no material (#1652).
void test_a_cook_says_what_its_documents_name() {
  const Project project{};
  const std::unique_ptr<er::AssetDatabase> database(new (std::nothrow)
                                                        er::AssetDatabase());
  ct::AssetGuid model{};
  const ct::AssetId skin =
      load_cooked_material(project, database.get(), &model);
  ct::AssetSidecar parent{};
  parent.guid = ct::generate_asset_guid();
  char named[ct::kAssetRefTextLength + 1U] = {};
  if ((skin == ct::kInvalidAssetId) ||
      !ct::format_asset_ref(ct::asset_ref_primary(parent.guid), named,
                            sizeof(named)) ||
      !project.write("base.mat", "{\"version\": 4}") ||
      !ct::write_asset_sidecar((project.root / "base.mat").string().c_str(),
                               parent) ||
      !project.refresh().ok) {
    g_tests.fail("a cooked model and another material could be taken in");
    return;
  }
  const ct::AssetMetadata *base = project.record("assets/base.mat");
  const ct::AssetId id = (base != nullptr) ? base->assetId : 0U;
  ct::AssetId users[2] = {};
  g_tests.check(
      project.write("hero.Skin.mat", std::string("{\"version\": 4, "
                                                 "\"parent\": \"") +
                                         named + "\"}") &&
          take_in_hero(project, model, {"hero.mesh", "hero.Skin.mat"}) &&
          (ct::find_asset_referrers(project.catalog.get(), id, users, 2U) ==
           1U) &&
          (users[0] == skin),
      "what a cook wrote references what it names, before the next refresh");
  std::error_code ec{};
  g_tests.check(fs::remove(project.root / "hero.Skin.mat", ec) &&
                    take_in_hero(project, model, {"hero.mesh"}) &&
                    (ct::find_asset_referrers(project.catalog.get(), id,
                                              nullptr, 0U) == 0U),
                "and what it no longer makes, nothing");
}

/// Gives the project a name while it lives, and so a place for what is kept
/// of its files. Nothing is kept there when it starts, nor when it ends.
struct NamedProject final {
  std::string record{};

  NamedProject() {
    char folder[1024] = {};
    if (engine::core::set_project_data_root(kProject) &&
        engine::core::project_data_dir(folder, sizeof(folder))) {
      record = std::string(folder) + "/asset_identities.txt";
    }
    forget();
  }
  NamedProject(const NamedProject &) = delete;
  NamedProject &operator=(const NamedProject &) = delete;
  ~NamedProject() {
    forget();
    engine::core::clear_project_data_root();
  }

  void forget() const {
    std::error_code ec{};
    fs::remove_all(record, ec);
  }
};

/// Copies the project's folder "kit", sidecars and all, to "pack".
bool copy_kit(const Project &project) {
  std::error_code ec{};
  fs::copy(project.root / "kit", project.root / "pack",
           fs::copy_options::recursive, ec);
  return !ec;
}

void test_copies_get_their_own_identities() {
  const Project project{};
  const NamedProject named{};
  if ((project.catalog == nullptr) || named.record.empty() ||
      !project.write("kit/coin.png", "coin") ||
      !project.write("kit/gem.png", "gem") || !project.refresh().ok ||
      !copy_kit(project)) {
    g_tests.fail("a folder of a named project could be taken in and copied");
    return;
  }
  const ct::AssetMetadata *coin = project.record("assets/kit/coin.png");
  const ct::AssetRef before = (coin != nullptr) ? coin->ref : ct::AssetRef{};
  const CountedLog said(
      "assets/pack/coin.png: this copy of assets/kit/coin.png "
      "has an identity of its own now (2 copies in all); "
      "what uses the original still does");
  const CountedLog clashes("claims the identity");
  const std::optional<std::uint64_t> copied = ct::content_signature(kProject);
  const rt::AssetRefreshReport report = project.refresh();
  g_tests.check(report.ok && (report.copies.size() == 2U) &&
                    (report.copies[0].path == "assets/pack/coin.png") &&
                    (report.copies[0].original == "assets/kit/coin.png") &&
                    (report.copies[1].path == "assets/pack/gem.png") &&
                    (report.copies[1].original == "assets/kit/gem.png"),
                "each copy is reported, and what it was copied of");
  coin = project.record("assets/kit/coin.png");
  const ct::AssetMetadata *copy = project.record("assets/pack/coin.png");
  g_tests.check(ct::asset_ref_is_valid(before) && (coin != nullptr) &&
                    (coin->ref == before) && (copy != nullptr) &&
                    ct::asset_ref_is_valid(copy->ref) &&
                    !(copy->ref == before) && (report.failed == 0U) &&
                    (clashes.count.lines == 0),
                "both are assets, the original the one it was");
  g_tests.check(said.count.lines == 1, "the Log says it in one line");
  g_tests.check(copied.has_value() && (ct::content_signature(kProject) ==
                                       *copied + report.signature),
                "and the caller knows the folder's signature after it");
}

/// The next session has a catalog of its own, and what the one before kept.
void test_the_next_session_tells_copies() {
  const Project project{};
  const NamedProject named{};
  const std::unique_ptr<ct::AssetCatalog> next(new (std::nothrow)
                                                   ct::AssetCatalog());
  if ((project.catalog == nullptr) || (next == nullptr) ||
      named.record.empty() || !project.write("kit/coin.png", "coin") ||
      !project.refresh().ok || !copy_kit(project)) {
    g_tests.fail("a folder could be copied after a session");
    return;
  }
  const CountedLog said(
      "assets/pack/coin.png: this copy of assets/kit/coin.png "
      "has an identity of its own now; what uses the "
      "original still does");
  const ct::Identification opened = rt::identify_project_assets(project.config);
  g_tests.check(opened.walked && (opened.copies.size() == 1U) &&
                    (opened.copies[0].path == "pack/coin.png") &&
                    (opened.copies[0].original == "kit/coin.png") &&
                    (said.count.lines == 1),
                "what was copied between two sessions is told as the second "
                "opens");
  const CountedLog clashes("claims the identity");
  const rt::AssetRefreshReport report = rt::refresh_project_assets(
      next.get(), nullptr, project.config, nullptr, nullptr);
  g_tests.check(report.ok && report.copies.empty() && (report.added == 2U) &&
                    (clashes.count.lines == 0),
                "and its catalog has two assets");
}

void test_copies_nobody_can_tell() {
  const Project project{};
  if ((project.catalog == nullptr) || !project.write("kit/coin.png", "coin") ||
      !project.refresh().ok || !copy_kit(project)) {
    g_tests.fail("a folder could be copied in a project without a name");
    return;
  }
  const CountedLog refused("no project is named");
  const CountedLog clashes("claims the identity");
  const rt::AssetRefreshReport report = project.refresh();
  g_tests.check(report.ok && report.copies.empty() &&
                    (refused.count.lines == 0) && (clashes.count.lines == 1),
                "without a place to keep what was there, two files with one "
                "identity are reported");
}

/// A folder has the name of the record.
void test_a_record_that_cannot_be_kept() {
  const Project project{};
  const NamedProject named{};
  std::error_code ec{};
  if ((project.catalog == nullptr) || named.record.empty() ||
      !fs::create_directories(named.record, ec) ||
      !project.write("kit/coin.png", "coin")) {
    g_tests.fail("the record's name could be taken");
    return;
  }
  const CountedLog unread("so copies made since this project was last open");
  const CountedLog unwritten("so copies made in this project from now on");
  g_tests.check(project.refresh().ok &&
                    (project.record("assets/kit/coin.png") != nullptr) &&
                    (unread.count.lines == 1) && (unwritten.count.lines == 1),
                "a project whose record can neither be read nor written is "
                "taken in, with a word on each");
  named.forget();
  g_tests.check(project.refresh().ok && fs::is_regular_file(named.record, ec) &&
                    (unread.count.lines == 1) && (unwritten.count.lines == 1),
                "and what is known is kept as soon as it can be");
}

void test_failures_are_named_up_to_a_limit() {
  const Project project{};
  bool written = project.catalog != nullptr;
  std::error_code ec{};
  for (int i = 0; i < 20; ++i) {
    // A folder holds the name the file's sidecar would have.
    const std::string name = "coin" + std::to_string(i) + ".png";
    written = project.write(name.c_str(), "coin") &&
              fs::create_directories(project.root / (name + ".meta"), ec) &&
              written;
  }
  if (!written) {
    g_tests.fail("twenty files could be written, their sidecars' names taken");
    return;
  }
  const CountedLog named("nothing refers to yet");
  const CountedLog counted("4 more files or folders");
  const CountedLog again("has no .meta sidecar");
  const rt::AssetRefreshReport report = project.refresh();
  g_tests.check(report.ok && (report.failed == 20U) && (report.added == 20U),
                "files that cannot be given an identity are catalogued still");
  g_tests.check((named.count.lines == 16) && (counted.count.lines == 1) &&
                    (again.count.lines == 0),
                "sixteen are named, once, and the rest are counted");
}

void test_nothing_without_a_project() {
  const Project project{};
  engine::EngineConfig none{};
  none.assetRoot = "";
  engine::EngineConfig unset{};
  unset.assetRoot = nullptr;
  g_tests.check((project.catalog != nullptr) &&
                    !rt::refresh_project_assets(project.catalog.get(), nullptr,
                                                none, nullptr, nullptr)
                         .ok &&
                    !rt::refresh_project_assets(project.catalog.get(), nullptr,
                                                unset, nullptr, nullptr)
                         .ok &&
                    !rt::refresh_project_assets(
                         nullptr, nullptr, project.config, nullptr, nullptr)
                         .ok,
                "without a project or a catalog there is nothing to refresh");
  g_tests.check(!rt::take_in_cook(nullptr, nullptr, project.config,
                                  "none.cookstamp", nullptr, nullptr) &&
                    !rt::take_in_cook(project.catalog.get(), nullptr,
                                      project.config, "none.cookstamp", nullptr,
                                      nullptr),
                "nor a cook to take in without a catalog or its stamp");
  engine::EngineConfig gone = project.config;
  gone.assetRoot = "project_assets_test_none";
  const CountedLog log("directory cannot be walked");
  g_tests.check(!rt::refresh_project_assets(project.catalog.get(), nullptr,
                                            gone, nullptr, nullptr)
                        .ok &&
                    (log.count.lines == 1),
                "a folder that is not there is said");
}

} // namespace

int main() {
  if (!engine::core::initialize_logging() || !engine::core::initialize_vfs() ||
      !engine::core::mount("assets", kProject)) {
    g_tests.fail("start logging and mount the project");
    return g_tests.finish("project_assets_test");
  }
  test_new_files_are_taken_in();
  test_a_moved_file_takes_what_was_loaded_along();
  test_files_that_take_anothers_name();
  test_a_model_renamed_with_its_cook();
  test_a_cook_takes_what_was_loaded_along();
  test_an_unreadable_folder_is_named_once();
  test_a_document_names_what_arrives_later();
  test_a_deleted_document_names_nothing();
  test_a_cook_says_what_its_documents_name();
  test_copies_get_their_own_identities();
  test_the_next_session_tells_copies();
  test_copies_nobody_can_tell();
  test_a_record_that_cannot_be_kept();
  test_failures_are_named_up_to_a_limit();
  test_nothing_without_a_project();
  engine::core::shutdown_vfs();
  engine::core::shutdown_logging();
  return g_tests.finish("project_assets_test");
}
