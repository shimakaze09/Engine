// Verifies that what the editor has open, selected or listed follows a file
// moved or renamed in another program (#1637), with the production pipeline
// running headless, the editor told by its own bridge that its window got the
// focus back, and its asset work done as its frame does it:
// - a material open with an unsaved edit, and the open scene with one, stay
//   open and unsaved, and Save writes them where they are now, never a stray
//   file where they were: before the editor has looked at the folder too, and
//   from the unsaved-changes prompt;
// - the asset the Inspector shows, a model's source included, the folder the
//   Assets panel lists and a source it shows open follow too, by the assets
//   that moved with them;
// - Recent Scenes lists the scene by its new name;
// - a file that was deleted is no longer selected, and a folder that was is
//   left for the one it was in;
// - a material that was deleted while it was open, or a model while it was
//   selected, is not taken for another of its name in the folder its
//   neighbour went to, then or later, and Save writes the material again where
//   it was;
// - the Log names a deleted file that others use, with the first of them, once
//   until it is back, and only the first sixteen of many; neither one that
//   moved nor one that nothing uses is named (#1652).
// There is no asset packer here, which is said once and stops only imports.

#include <cstdint>
#include <cstring>
#include <filesystem>
#include <fstream>
#include <iterator>
#include <memory>
#include <new>
#include <string>
#include <system_error>
#include <vector>

#include "../unit/editor_scene_document_fixture.h"
#include "editor_asset_documents.h"
#include "editor_asset_index.h"
#include "editor_asset_move_follow.h"
#include "editor_asset_refresh.h"
#include "editor_material_edit.h"
#include "editor_scene_document.h"
#include "editor_session.h"
#include "engine/core/logging.h"
#include "engine/core/platform_event.h"
#include "engine/editor/editor.h"
#include "engine/engine.h"
#include "engine/runtime/editor_bridge.h"
#include "engine/runtime/engine_pipeline.h"
#include "engine/runtime/world.h"

#include "../asset_root.h"
#include "../environment.h"
#include "../test_harness.h"

namespace {

namespace fs = std::filesystem;
namespace rt = engine::runtime;
using namespace engine::editor;

engine::tests::TestContext g_tests{};

constexpr const char *kProject = "editor_outside_move_project";
constexpr const char *kStateFolder = "editor_outside_move_state";
constexpr const char *kRecentFolder = "editor_outside_move_recent";
/// The editor's clock, moved on by the frames the test runs.
std::uint64_t g_nowNs = 1U;
/// The bridge the editor registers, which this run's own stands in for.
const rt::EditorBridge *g_editor = nullptr;

bool bridge_is_playing() noexcept { return false; }
bool bridge_is_paused() noexcept { return false; }

fs::path in_project(const char *relative) {
  return fs::path(kProject) / relative;
}

bool exists(const char *relative) {
  std::error_code ec{};
  return fs::exists(in_project(relative), ec);
}

bool write_text(const char *relative, const std::string &text) {
  std::error_code ec{};
  fs::create_directories(in_project(relative).parent_path(), ec);
  std::ofstream out(in_project(relative), std::ios::binary | std::ios::trunc);
  out << text;
  out.close();
  return out.good();
}

std::string text_of(const char *relative) {
  std::ifstream in(in_project(relative), std::ios::binary);
  return std::string((std::istreambuf_iterator<char>(in)),
                     std::istreambuf_iterator<char>());
}

/// Renames a file or a folder of the project as a file manager does; a
/// file's .meta goes with it, as an author who knows it takes it along.
bool rename_outside(const char *from, const char *to) {
  std::error_code ec{};
  fs::create_directories(in_project(to).parent_path(), ec);
  const bool folder = fs::is_directory(in_project(from), ec);
  fs::rename(in_project(from), in_project(to), ec);
  if (!ec) {
    fs::rename(in_project((std::string(from) + ".meta").c_str()),
               in_project((std::string(to) + ".meta").c_str()), ec);
  }
  return !ec || folder;
}

/// The path the Assets panel lists the project's file or folder at `relative`
/// by.
std::string listed(const char *relative) {
  char path[kMaxAssetIndexPath] = {};
  static_cast<void>(asset_listed_path(
      (std::string("assets/") + relative).c_str(), path, sizeof(path)));
  return path;
}

/// The editor's window gets the focus back, and frames run until it has
/// looked at the folder for the last time.
void come_back() {
  engine::core::PlatformEvent focus{};
  focus.kind = engine::core::PlatformEventKind::WindowFocusGained;
  // The editor hears of nothing until it has its window, which this run does
  // without.
  editor_session().initialized = true;
  g_editor->process_event(focus);
  editor_session().initialized = false;
  g_tests.check(editor_session().assetRefresh.lookAtNs != 0U,
                "the focus has the editor look at the folder");
  for (int frame = 0;
       (frame < 200) && (editor_session().assetRefresh.lookAtNs != 0U);
       ++frame) {
    g_nowNs += 250ULL * 1000000ULL;
    update_project_assets(g_nowNs);
  }
  g_tests.check(editor_session().assetRefresh.lookAtNs == 0U,
                "the looks at the folder come to an end");
}

/// One finished edit of the open material, as its panel makes it.
void edit_roughness(float roughness) {
  MaterialEditorState &state = material_editor_state();
  const engine::renderer::Material before = state.buffer;
  const engine::renderer::MaterialTextureSlots slots = state.textureSlots;
  state.buffer.roughness = roughness;
  material_editor_apply_frame(before, slots, true, false);
}

/// Whether the project's material at `relative` has that roughness.
bool roughness_is(const char *relative, const char *roughness) {
  return text_of(relative).find(std::string("\"roughness\": ") + roughness) !=
         std::string::npos;
}

/// Saves the open material as its author does.
bool save_material() {
  return save_editor_document(material_editor_document(), false);
}

bool material_is_at(const char *path) {
  return std::strcmp(material_editor_state().virtualPath, path) == 0;
}

/// The open material and the open scene, both unsaved, in a folder that is
/// renamed.
void check_open_documents() {
  open_material_editor("assets/level/stone.mat");
  edit_roughness(0.25F);
  const std::string scene = in_project("level/start.scene").string();
  g_tests.check(perform_scene_save_as(scene.c_str()), "save a scene there");
  editor_session().document.unrecordedEdit = true;
  come_back();
  g_tests.check(rename_outside("level", "arena"), "rename their folder");
  come_back();

  g_tests.check(material_is_at("assets/arena/stone.mat") &&
                    (material_editor_state().buffer.roughness == 0.25F) &&
                    material_editor_is_dirty(),
                "the material is open where it is now, its edit unsaved");
  g_tests.check(save_material() && roughness_is("arena/stone.mat", "0.25"),
                "and saves there");
  g_tests.check((listed("arena/start.scene") == scene_document_path()) &&
                    scene_document_is_dirty() && perform_scene_save() &&
                    !scene_document_is_dirty(),
                "so does the open scene, which was as unsaved");
  g_tests.check(!exists("level") && exists("arena/start.scene"),
                "nothing comes back where they were");
  g_tests.check(
      (recent_scene_count() == 1U) &&
          (std::strcmp(recent_scene_at(0U), "arena/start.scene") == 0),
      "Recent Scenes has the scene by its new name");
}

/// Both again, each saved right after its folder was renamed, when the editor
/// has not looked at it since: it knows them by paths where nothing is left.
void check_saved_at_once() {
  edit_roughness(0.5F);
  g_tests.check(rename_outside("arena", "court"), "rename their folder again");
  g_tests.check(save_material() && !material_editor_is_dirty() &&
                    roughness_is("court/stone.mat", "0.5") && !exists("arena"),
                "a material saved right then is written where it went");
  editor_session().document.unrecordedEdit = true;
  g_tests.check(rename_outside("court", "arena"), "rename it back");
  g_tests.check(perform_scene_save() && !scene_document_is_dirty() &&
                    (listed("arena/start.scene") == scene_document_path()) &&
                    exists("arena/start.scene") && !exists("court"),
                "and so is a scene");
  edit_roughness(0.75F);
  open_material_editor("assets/arena/extra/deep/moss.mat");
  g_tests.check(material_editor_state().unsavedPromptOpen &&
                    rename_outside("arena", "court"),
                "rename it while the prompt asks about unsaved changes");
  prompt_save_editor_document(material_editor_document());
  g_tests.check(roughness_is("court/stone.mat", "0.75") && !exists("arena") &&
                    material_is_at("assets/court/extra/deep/moss.mat"),
                "its Save writes there too, and goes on to the material that "
                "was asked for, which moved as well");
  open_material_editor("assets/court/stone.mat");
  g_tests.check(material_is_at("assets/court/stone.mat") &&
                    rename_outside("court", "arena"),
                "rename it back once more");
  come_back();
}

/// What the Inspector and the Assets panel show, in a folder that is renamed:
/// a model's source has no record in the catalog, and goes where the assets
/// beside it went.
void check_panel() {
  ContentBrowserState &browser = editor_session().contentBrowser;
  content_browser_navigate(listed("arena").c_str());
  select_asset(listed("arena/statue.gltf").c_str());
  content_browser_toggle_expanded(browser, listed("arena/statue.gltf").c_str());
  g_tests.check(rename_outside("arena", "hall"), "rename the folder it lists");
  come_back();
  g_tests.check(listed("hall") == browser.filter.folder,
                "the Assets panel goes on listing it");
  g_tests.check(listed("hall/statue.gltf") ==
                    editor_session().selectedAssetPath,
                "the model the Inspector shows is still shown");
  g_tests.check(
      (browser.expandedCount == 1U) &&
          content_browser_expanded(browser, listed("hall/statue.gltf").c_str()),
      "and still open in the panel");
}

/// A selected file, and the folder the panel lists, that are deleted.
void check_deleted() {
  content_browser_navigate(listed("hall/extra/deep").c_str());
  select_asset(listed("hall/extra/deep/moss.mat").c_str());
  std::error_code ec{};
  fs::remove_all(in_project("hall/extra"), ec);
  come_back();
  g_tests.check(editor_session().selectedAssetPath[0] == '\0',
                "a deleted file is not selected");
  g_tests.check(listed("hall") == editor_session().contentBrowser.filter.folder,
                "and the panel lists the nearest folder that is still there");
}

bool delete_with_sidecar(const char *relative) {
  std::error_code ec{};
  return fs::remove(in_project(relative), ec) &&
         fs::remove(in_project((std::string(relative) + ".meta").c_str()), ec);
}

/// The open material and the selected model are deleted, and what is beside
/// them moved to a folder that has another file of each name.
void check_deleted_document() {
  const std::string other = "{\"version\": 4, \"metallic\": 0.5}\n";
  g_tests.check(write_text("hall/brick.mat", "{\"version\": 4}\n") &&
                    write_text("hall/tile.mat", "{\"version\": 4}\n") &&
                    write_text("attic/stone.mat", other) &&
                    write_text("attic/statue.gltf", "{ }\n"),
                "copy other files in");
  come_back();
  select_asset(listed("hall/statue.gltf").c_str());
  g_tests.check(rename_outside("hall/brick.mat", "attic/brick.mat") &&
                    delete_with_sidecar("hall/stone.mat") &&
                    delete_with_sidecar("hall/statue.gltf"),
                "move a material, and delete the open one and the model");
  come_back();
  g_tests.check(editor_session().selectedAssetPath[0] == '\0',
                "the selected model is not taken for another of its name");
  g_tests.check(material_is_at("assets/hall/stone.mat"),
                "nor is the open material");
  g_tests.check(rename_outside("hall/tile.mat", "attic/tile.mat"),
                "move another material there later");
  come_back();
  g_tests.check(material_is_at("assets/hall/stone.mat"), "nor is it then");
  edit_roughness(0.125F);
  g_tests.check(save_material() && roughness_is("hall/stone.mat", "0.125") &&
                    (text_of("attic/stone.mat") == other),
                "and saving it writes it again where it was, and leaves that "
                "one alone");
}

/// Keeps what is logged of assets in use that are gone.
void keep_gone_line(engine::core::LogLevel level, const char * /*channel*/,
                    const char *message, void *userData) noexcept {
  if ((level == engine::core::LogLevel::Warning) &&
      (std::strstr(message, "still use") != nullptr)) {
    static_cast<std::vector<std::string> *>(userData)->emplace_back(message);
  }
}

/// A material that two others name as their parent: moved, deleted, put back
/// and deleted again.
void check_deleted_in_use(const std::vector<std::string> &gone) {
  const std::string guid = "6d4b0f2e-93a7-4c15-8e6b-27f1d05a9c38";
  const std::string plain = "{\"version\": 4}\n";
  const std::string child = "{\"version\": 4, \"parent\": \"" + guid + "\"}\n";
  const std::string meta =
      "{\"schemaVersion\": 1, \"guid\": \"" + guid + "\"}\n";
  g_tests.check(write_text("yard/base.mat", plain) &&
                    write_text("yard/base.mat.meta", meta) &&
                    write_text("yard/box.mat", child) &&
                    write_text("yard/crate.mat", child) &&
                    write_text("yard/unused.mat", plain),
                "copy in a material that two others use, and one of no use");
  come_back();
  g_tests.check(rename_outside("yard/base.mat", "yard/stone.mat"),
                "move the one they use");
  come_back();
  g_tests.check(gone.empty(), "one that moved is not said to be gone");
  g_tests.check(delete_with_sidecar("yard/stone.mat") &&
                    delete_with_sidecar("yard/unused.mat"),
                "delete both");
  come_back();
  g_tests.check((gone.size() == 1U) &&
                    (gone[0] ==
                     "assets/yard/stone.mat: the asset that was here is gone, "
                     "but assets/yard/box.mat and 1 more still use it; bring "
                     "it back, or choose another asset there"),
                "the Log names the one in use, and what uses it");
  g_tests.check(write_text("yard/other.mat", plain), "copy another one in");
  come_back();
  g_tests.check(gone.size() == 1U, "it is not said again");
  g_tests.check(write_text("yard/stone.mat", plain) &&
                    write_text("yard/stone.mat.meta", meta),
                "put it back");
  come_back();
  g_tests.check((gone.size() == 1U) && delete_with_sidecar("yard/stone.mat"),
                "then delete it again");
  come_back();
  g_tests.check(gone.size() == 2U, "which is said");
}

/// Eighteen materials a scene names, all deleted at once.
void check_many_deleted_in_use(std::vector<std::string> &gone) {
  std::vector<std::string> names{};
  std::string scene = "{\"version\": 6, \"used\": [";
  bool ready = true;
  for (int i = 10; i < 28; ++i) {
    names.push_back("shed/m" + std::to_string(i) + ".mat");
    scene += ((i == 10) ? "\"assets/" : ", \"assets/") + names.back() + "\"";
    ready = write_text(names.back().c_str(), "{\"version\": 4}\n") && ready;
  }
  g_tests.check(ready && write_text("yard/all.scene", scene + "]}\n"),
                "copy in a scene and what it uses");
  come_back();
  gone.clear();
  for (const std::string &name : names) {
    ready = delete_with_sidecar(name.c_str()) && ready;
  }
  come_back();
  g_tests.check(
      ready && (gone.size() == 17U) &&
          gone[0].starts_with("assets/shed/m10.mat: ") &&
          (gone[0].find("assets/yard/all.scene still uses it") !=
           std::string::npos) &&
          gone[15].starts_with("assets/shed/m25.mat: ") &&
          (gone[16] == "assets that documents still use are gone: 2 more"),
      "sixteen are named and the rest counted");
}

/// OutsideMoves by itself: an asset by name, a folder by what left it, and
/// nothing for a path that is still there or that nothing explains.
void check_where_paths_went() {
  OutsideMoves moves{};
  char now[kMaxAssetIndexPath] = {};
  g_tests.check(moves.empty() && !moves.find("assets/gone", now, sizeof(now)),
                "without moves nothing moved");
  moves.add("assets/old/deep/a.mat", "assets/hall/a.mat");
  moves.add("assets/old/stone.mat", "assets/hall/stone.mat");
  g_tests.check(moves.find("assets/old/stone.mat", now, sizeof(now)) &&
                    (std::strcmp(now, "assets/hall/stone.mat") == 0),
                "an asset is where it was found");
  g_tests.check(moves.find("assets/old/statue.gltf", now, sizeof(now)) == false,
                "the first asset by name went elsewhere than its folder");
  OutsideMoves folder{};
  folder.add("assets/old/stone.mat", "assets/hall/stone.mat");
  g_tests.check(folder.find("assets/old", now, sizeof(now)) &&
                    (std::strcmp(now, "assets/hall") == 0),
                "a folder went where the asset in it did");
  g_tests.check(folder.find("assets/old/statue.gltf", now, sizeof(now)) &&
                    (std::strcmp(now, "assets/hall/statue.gltf") == 0),
                "with the files that are no assets");
  g_tests.check(!folder.find("assets/old/none.gltf", now, sizeof(now)),
                "but not to where no such file is");
  g_tests.check(!folder.find("assets/older/statue.gltf", now, sizeof(now)) &&
                    !folder.find("assets/hall/statue.gltf", now, sizeof(now)),
                "a folder of a longer name, or a file still there, did not go");
  char small[8] = {};
  g_tests.check(!folder.find("assets/old/stone.mat", small, sizeof(small)),
                "a path that does not fit is refused");
}

void count_packer_line(engine::core::LogLevel level, const char * /*channel*/,
                       const char *message, void *userData) noexcept {
  if ((level == engine::core::LogLevel::Warning) &&
      (std::strstr(message, "no asset packer") != nullptr)) {
    ++*static_cast<int *>(userData);
  }
}

void run_checks() {
  int packerLines = 0;
  g_tests.check(
      engine::core::log_register_sink(&count_packer_line, &packerLines),
      "watch the log");
  // The panel's own state goes beside the project, not to the developer's.
  content_browser_state_set_directory_override_for_tests(kStateFolder);
  content_browser_state_reset();
  content_browser_state_load_once();
  engine::tests::RecentScenesGuard recent;
  std::unique_ptr<rt::World> world(new (std::nothrow) rt::World());
  if ((world == nullptr) || !recent.arm(kRecentFolder)) {
    g_tests.fail("set up a world for the scene");
    return;
  }
  editor_set_world(world.get());
  check_open_documents();
  check_saved_at_once();
  check_panel();
  check_deleted();
  check_where_paths_went();
  check_deleted_document();
  std::vector<std::string> gone{};
  g_tests.check(engine::core::log_register_sink(&keep_gone_line, &gone),
                "watch the log for what is gone");
  check_deleted_in_use(gone);
  check_many_deleted_in_use(gone);
  engine::core::log_unregister_sink(&keep_gone_line, &gone);
  g_tests.check(packerLines == 1, "the missing packer is said once");
  editor_set_world(nullptr);
  g_tests.check(recent.disarm(), "the real recent-scenes file is untouched");
  reset_material_editor();
  content_browser_state_reset();
  content_browser_state_set_directory_override_for_tests("");
  engine::core::log_unregister_sink(&count_packer_line, &packerLines);
}

/// Bootstraps the engine on the project and runs the checks.
void run_engine() {
  rt::EditorBridge bridge{};
  bridge.is_playing = &bridge_is_playing;
  bridge.is_paused = &bridge_is_paused;
  rt::set_editor_bridge(&bridge);
  engine::EngineConfig config{};
  config.core.platform.headless = true;
  config.assetMount = "assets";
  config.assetRoot = kProject;
  const std::string engineRoot = engine::tests::engine_root_path();
  config.engineRoot = engineRoot.c_str();
  config.editorAssetRoot = kProject;
  config.editorScenePath = "editor_outside_move_missing.scene";
  if (!engine::bootstrap(config)) {
    g_tests.fail("bootstrap");
  } else {
    engine::EnginePipeline pipeline;
    if (!pipeline.initialize(0U)) {
      g_tests.fail("initialize the pipeline");
    } else {
      run_checks();
    }
    pipeline.teardown();
    engine::shutdown();
  }
  rt::set_editor_bridge(nullptr);
}

} // namespace

int main() {
  static_cast<void>(engine::tests::set_environment(
      "ENGINE_ASSET_PACKER", "editor_outside_move_project/no_packer_here"));
  std::error_code ec{};
  for (const char *folder : {kProject, kStateFolder, kRecentFolder}) {
    fs::remove_all(folder, ec);
  }
  if (!write_text("level/stone.mat",
                  "{\"version\": 4, \"roughness\": 0.5}\n") ||
      !write_text("level/statue.gltf", "{}\n") ||
      !write_text("level/extra/deep/moss.mat", "{\"version\": 4}\n")) {
    g_tests.fail("write the project");
    return g_tests.finish("editor outside move tests");
  }
  g_editor = rt::editor_bridge();
  if ((g_editor == nullptr) || (g_editor->process_event == nullptr)) {
    g_tests.fail("the editor registers its bridge");
    return g_tests.finish("editor outside move tests");
  }
  run_engine();
  for (const char *folder : {kProject, kStateFolder, kRecentFolder}) {
    fs::remove_all(folder, ec);
  }
  return g_tests.finish("editor outside move tests");
}
