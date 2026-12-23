// Verifies what an agent's scene_open, scene_save and entity commands do in
// the editor (#1622, #1623, #1651): through the console commands an MCP call
// runs, the editor's own bridge and the production pipeline running headless,
// on a project of two scenes. While the editor is not in Play both act on its
// scene document: the opened or saved scene is the one Save writes next,
// so a Save never puts one scene's content in another's file, its undo
// history starts afresh, and unsaved changes, an Inspector edit in
// progress among them, are dropped only when the agent says so. In Play
// and until Stop has restored the scene, scene_save is refused, since the
// World is the game's; scene_open changes the played World alone, and is
// refused while Play is paused rather than hold the agent's next call. A
// file.save that writes nothing fails with the reason and leaves no prompt
// waiting for a person.

#include <filesystem>
#include <fstream>
#include <iterator>
#include <string>
#include <system_error>

#include "../unit/editor_scene_document_fixture.h"
#include "agent_commands.h"
#include "editor_action_commands.h"
#include "editor_commands.h"
#include "editor_component_registry.h"
#include "editor_play_mode.h"
#include "editor_scene_document.h"
#include "editor_session.h"
#include "editor_startup_scene.h"
#include "engine/core/console.h"
#include "engine/editor/editor.h"
#include "engine/engine.h"
#include "engine/runtime/editor_bridge.h"
#include "engine/runtime/engine_pipeline.h"
#include "engine/runtime/world.h"
#include "engine/scripting/scripting.h"

#include "../asset_root.h"
#include "../test_harness.h"

namespace {

namespace ed = engine::editor;
namespace fs = std::filesystem;
namespace rt = engine::runtime;

engine::tests::TestContext g_tests{};

constexpr const char *kProject = "editor_agent_scene_project";
constexpr const char *kProjectFile = "editor_agent_scene.project";

/// A scene of named entities, an entity each for `names`' letters.
std::string scene_text(const std::string &names) {
  std::string text = "{\n  \"version\": 6,\n  \"entities\": [";
  for (std::size_t i = 0U; i < names.size(); ++i) {
    text += (i == 0U) ? "\n" : ",\n";
    text += "    {\"persistentId\": " + std::to_string(i + 1U) +
            ", \"components\": {\"Transform\": {\"position\": [0, 0, 0], "
            "\"rotation\": [0, 0, 0, 1], \"scale\": [1, 1, 1], "
            "\"parentId\": 0}, \"name\": \"Entity" +
            names[i] + "\"}}";
  }
  return text + "\n  ]\n}\n";
}

fs::path in_project(const char *name) { return fs::path(kProject) / name; }

void write_text(const fs::path &path, const std::string &text) {
  std::ofstream out(path, std::ios::binary | std::ios::trunc);
  out << text;
}

std::string read_text(const fs::path &path) {
  std::ifstream in(path, std::ios::binary);
  return std::string((std::istreambuf_iterator<char>(in)),
                     std::istreambuf_iterator<char>());
}

/// Whether the file `name` holds an entity called `entity`.
bool file_has(const char *name, const char *entity) {
  return read_text(in_project(name)).find("\"" + std::string(entity) + "\"") !=
         std::string::npos;
}

/// Runs `line` as an MCP call does, then the rest of its frame.
engine::core::ConsoleResult call(engine::EnginePipeline &pipeline,
                                 const std::string &line) {
  engine::core::ConsoleResult result{};
  static_cast<void>(engine::core::console_execute(line.c_str(), &result));
  if (!pipeline.execute_frame()) {
    g_tests.fail("a frame runs");
  }
  return result;
}

/// Whether `result` is a refusal that names `mention`.
bool refused(const engine::core::ConsoleResult &result, const char *mention) {
  return !result.ok &&
         (std::string(result.error).find(mention) != std::string::npos);
}

/// Whether a line the console still holds has `text`.
bool printed(const char *text) {
  char line[1200] = {};
  for (std::size_t i = 0U; i < engine::core::console_output_line_count(); ++i) {
    if (engine::core::console_get_output_line(i, line, sizeof(line)) &&
        (std::string(line).find(text) != std::string::npos)) {
      return true;
    }
  }
  return false;
}

bool world_has(const char *entity) {
  const rt::World *world = ed::editor_session().world;
  return (world != nullptr) &&
         (world->find_entity_by_name(entity) != rt::kInvalidEntity);
}

/// Whether the editor's open scene is the project's `name`, unmodified.
bool open_and_clean(const char *name) {
  std::error_code ec{};
  return ed::scene_document_has_path() &&
         fs::equivalent(ed::scene_document_path(), in_project(name), ec) &&
         !ec && !ed::scene_document_is_dirty();
}

/// Stops Play, puts the project's files as they were and opens its startup
/// scene, so each group starts from the same editor.
bool start_over(engine::EnginePipeline &pipeline) {
  ed::stop_play_mode();
  const bool ran = pipeline.execute_frame();
  engine::scripting::clear_pending_scene_op();
  write_text(in_project("main.scene"), scene_text("AB"));
  write_text(in_project("other.scene"), scene_text("C"));
  std::error_code ec{};
  fs::remove(in_project("fresh.scene"), ec);
  fs::remove(in_project("fresh.scene.meta"), ec);
  const std::string main = fs::absolute(in_project("main.scene"), ec).string();
  return ran && ed::perform_scene_open(main.c_str()) &&
         open_and_clean("main.scene");
}

/// The P0: Save after an agent opened another scene wrote that scene over
/// the one that was open before.
void check_open_is_the_document(engine::EnginePipeline &pipeline) {
  g_tests.check(start_over(pipeline), "start: the open is the document");
  const std::string main = read_text(in_project("main.scene"));
  g_tests.check(call(pipeline, "scene_open assets/other.scene").ok &&
                    world_has("EntityC") && !world_has("EntityA"),
                "scene_open puts the scene in the World");
  g_tests.check(open_and_clean("other.scene"),
                "the opened scene is the editor's document");
  g_tests.check(call(pipeline, "entity_create {\"name\":\"Added\"}").ok &&
                    call(pipeline, "action file.save").ok &&
                    file_has("other.scene", "Added") &&
                    file_has("other.scene", "EntityC"),
                "Save writes the scene the agent opened");
  g_tests.check(read_text(in_project("main.scene")) == main,
                "Save leaves the scene that was open before as it was");
  char entry[ed::kMaxRecentPathLength] = {};
  g_tests.check(
      ed::recent_scene_entry(in_project("other.scene").string().c_str(), entry,
                             sizeof(entry)) &&
          (std::string(ed::recent_scene_at(0U)) == entry),
      "the opened scene is first in Recent Scenes");
}

/// Unsaved changes are never dropped unless the agent says so.
void check_unsaved_changes(engine::EnginePipeline &pipeline) {
  g_tests.check(start_over(pipeline), "start: unsaved changes");
  g_tests.check(call(pipeline, "entity_create {\"name\":\"Unsaved\"}").ok,
                "an agent's edit is unsaved");
  g_tests.check(refused(call(pipeline, "scene_open assets/other.scene"),
                        "unsaved changes") &&
                    world_has("Unsaved") && world_has("EntityA") &&
                    ed::scene_document_is_dirty(),
                "scene_open is refused over unsaved changes, keeping them");
  g_tests.check(refused(call(pipeline, "scene_open assets/other.scene false"),
                        "unsaved changes") &&
                    world_has("Unsaved"),
                "discard false is the same as leaving it out");
  g_tests.check(call(pipeline, "scene_open assets/other.scene true").ok &&
                    open_and_clean("other.scene") && !world_has("Unsaved"),
                "discard true drops them and opens the scene");
  g_tests.check(!call(pipeline, "action edit.undo").ok && world_has("EntityC"),
                "the dropped scene's undo history does not act on this one");
  g_tests.check(!file_has("main.scene", "Unsaved"),
                "the dropped changes are written nowhere");
}

/// A change still being made in the Inspector counts as unsaved.
void check_edit_in_progress(engine::EnginePipeline &pipeline) {
  g_tests.check(start_over(pipeline), "start: an edit in progress");
  const rt::Entity entity =
      ed::editor_session().world->find_entity_by_name("EntityA");
  ed::ComponentEditSnapshot before{};
  bool staged = ed::capture_component_snapshot(ed::ComponentEditType::Transform,
                                               entity, &before);
  ed::ComponentEditSnapshot after = before;
  after.transform.position.x = 3.0F;
  staged =
      staged && ed::inspector_stage_component_edit(
                    entity, ed::ComponentEditType::Transform, before, after);
  g_tests.check(staged &&
                    refused(call(pipeline, "scene_open assets/other.scene"),
                            "unsaved changes"),
                "scene_open is refused while a person is changing a value");
  g_tests.check(call(pipeline, "action edit.undo").ok &&
                    !ed::scene_document_is_dirty(),
                "the change is recorded, as one undo step");
}

/// scene_save is Save As: the document takes the file and is clean.
void check_save_is_the_document(engine::EnginePipeline &pipeline) {
  g_tests.check(start_over(pipeline), "start: the save is the document");
  g_tests.check(call(pipeline, "entity_create {\"name\":\"First\"}").ok &&
                    call(pipeline, "scene_save assets/main.scene").ok &&
                    file_has("main.scene", "First") &&
                    open_and_clean("main.scene"),
                "scene_save to the open scene's file leaves it unmodified");
  g_tests.check(call(pipeline, "entity_create {\"name\":\"Second\"}").ok &&
                    call(pipeline, "action file.save").ok &&
                    file_has("main.scene", "Second") &&
                    !ed::scene_document_conflict_open(),
                "a Save after it is written, not taken for an outside change");
  const std::string main = read_text(in_project("main.scene"));
  g_tests.check(call(pipeline, "scene_save assets/fresh.scene").ok &&
                    open_and_clean("fresh.scene") &&
                    call(pipeline, "entity_create {\"name\":\"Third\"}").ok &&
                    call(pipeline, "action file.save").ok &&
                    file_has("fresh.scene", "Third") &&
                    (read_text(in_project("main.scene")) == main),
                "scene_save to a new file makes that the open scene");
}

/// An untitled scene gets its file, and its identity, from scene_save.
void check_untitled(engine::EnginePipeline &pipeline) {
  g_tests.check(start_over(pipeline), "start: an untitled scene");
  g_tests.check(call(pipeline, "action file.new_scene").ok &&
                    call(pipeline, "entity_create {\"name\":\"Made\"}").ok &&
                    refused(call(pipeline, "action file.save"), "scene_save"),
                "Save with no file names scene_save");
  g_tests.check(call(pipeline, "scene_save assets/fresh.scene").ok &&
                    open_and_clean("fresh.scene") &&
                    fs::exists(in_project("fresh.scene.meta")),
                "scene_save gives it a file and an identity");
  g_tests.check(call(pipeline, "action file.save").ok &&
                    call(pipeline, "action file.new_scene").ok &&
                    !ed::scene_document_has_path(),
                "Save and New Scene then run unattended");
}

/// In Play the World is the game's: it is never written over a scene, and
/// what scene_open does to it ends with the session.
void check_play(engine::EnginePipeline &pipeline) {
  g_tests.check(start_over(pipeline), "start: Play");
  const std::string main = read_text(in_project("main.scene"));
  g_tests.check(call(pipeline, "action play.play_stop").ok &&
                    call(pipeline, "entity_create {\"name\":\"Spawned\"}").ok &&
                    refused(call(pipeline, "scene_save assets/main.scene"),
                            "play.play_stop") &&
                    (read_text(in_project("main.scene")) == main),
                "scene_save is refused in Play, naming how to stop it");
  g_tests.check(refused(call(pipeline, "scene_save assets/fresh.scene"),
                        "play.play_stop") &&
                    !fs::exists(in_project("fresh.scene")),
                "to a new file as well, as Save As is");
  g_tests.check(call(pipeline, "scene_open assets/other.scene").ok &&
                    world_has("EntityC") && !world_has("EntityA"),
                "scene_open in Play changes the played World");
  g_tests.check(call(pipeline, "action play.play_stop").ok &&
                    world_has("EntityA") && !world_has("EntityC") &&
                    open_and_clean("main.scene"),
                "Stop brings back the scene that was open, unmodified");
  g_tests.check(call(pipeline, "action file.save").ok &&
                    file_has("main.scene", "EntityA") &&
                    !file_has("main.scene", "Spawned") &&
                    !file_has("main.scene", "EntityC"),
                "Save after Stop writes the authored scene");
}

/// Between a person's Stop and the frame that restores the scene, the
/// World is still the played one.
void check_stop_pending(engine::EnginePipeline &pipeline) {
  g_tests.check(start_over(pipeline), "start: a Stop not finished");
  const std::string main = read_text(in_project("main.scene"));
  g_tests.check(call(pipeline, "action play.play_stop").ok &&
                    call(pipeline, "entity_create {\"name\":\"Spawned\"}").ok,
                "Play spawns an entity");
  ed::stop_play_mode();
  engine::core::ConsoleResult save{};
  static_cast<void>(
      engine::core::console_execute("scene_save assets/main.scene", &save));
  engine::core::ConsoleResult fileSave{};
  static_cast<void>(
      engine::core::console_execute("action file.save", &fileSave));
  g_tests.check(!save.ok && !fileSave.ok && !ed::world_is_editable() &&
                    (read_text(in_project("main.scene")) == main),
                "nothing saves the played World once Stop is pressed");
  g_tests.check(pipeline.execute_frame() && !world_has("Spawned") &&
                    ed::world_is_editable() &&
                    call(pipeline, "action file.save").ok &&
                    !file_has("main.scene", "Spawned"),
                "Save runs again once the scene is restored");
}

/// A paused Play never leaves the agent waiting (#1623).
void check_paused(engine::EnginePipeline &pipeline) {
  g_tests.check(start_over(pipeline), "start: a paused Play");
  g_tests.check(call(pipeline, "action play.play_stop").ok &&
                    call(pipeline, "action play.pause").ok &&
                    refused(call(pipeline, "scene_open assets/other.scene"),
                            "play.pause"),
                "scene_open is refused while Play is paused, naming Resume");
  g_tests.check(!rt::agent_scene_change_pending() && world_has("EntityA"),
                "nothing holds the agent's next call");
  g_tests.check(call(pipeline, "action play.pause").ok &&
                    call(pipeline, "scene_open assets/other.scene").ok &&
                    world_has("EntityC") && !rt::agent_scene_change_pending(),
                "once resumed it opens");
}

/// A Save that wrote nothing says so, and why, and waits for nobody.
void check_save_reports(engine::EnginePipeline &pipeline) {
  g_tests.check(start_over(pipeline), "start: a Save that writes nothing");
  const std::string outside = scene_text("XYZ");
  write_text(in_project("main.scene"), outside);
  g_tests.check(refused(call(pipeline, "action file.save"), "scene_save") &&
                    !ed::scene_document_conflict_open() &&
                    (read_text(in_project("main.scene")) == outside),
                "a Save over an outside change fails, naming the way on");
  g_tests.check(call(pipeline, "scene_open assets/main.scene").ok &&
                    world_has("EntityX") && open_and_clean("main.scene"),
                "scene_open reads the changed file again");
  write_text(in_project("main.scene"), scene_text("AB"));
  g_tests.check(call(pipeline, "scene_save assets/main.scene").ok &&
                    file_has("main.scene", "EntityX") &&
                    open_and_clean("main.scene"),
                "scene_save overwrites it");

  std::error_code ec{};
  fs::create_directories(in_project("gone"), ec);
  g_tests.check(call(pipeline, "scene_save assets/gone/level.scene").ok,
                "a scene is saved in a folder");
  fs::remove_all(in_project("gone"), ec);
  g_tests.check(refused(call(pipeline, "action file.save"), "failed to write"),
                "a Save that cannot write fails with the reason");
}

/// A scene that does not open changes nothing.
void check_refused_open(engine::EnginePipeline &pipeline) {
  g_tests.check(start_over(pipeline), "start: a scene that does not open");
  write_text(in_project("broken.scene"), "{\"version\": 6, \"entities\": 3}");
  g_tests.check(!call(pipeline, "scene_open assets/missing.scene").ok &&
                    !call(pipeline, "scene_open assets/broken.scene").ok &&
                    !call(pipeline, "scene_open ../main.scene").ok &&
                    world_has("EntityA") && open_and_clean("main.scene"),
                "a missing, broken or outside scene leaves the open one");
  g_tests.check(!call(pipeline, "scene_save assets/nowhere/x.scene").ok &&
                    !call(pipeline, "scene_save ../x.scene").ok &&
                    open_and_clean("main.scene"),
                "a scene_save that cannot write leaves the document");
}

/// The editor gives an entity an id from all of its type's range (#1651), so
/// about half of them are above a signed integer's.
void check_every_id(engine::EnginePipeline &pipeline) {
  g_tests.check(start_over(pipeline), "start: an id in the upper half");
  std::string scene = scene_text("C");
  const std::string low = "\"persistentId\": 1,";
  scene.replace(scene.find(low), low.size(), "\"persistentId\": 3640429360,");
  write_text(in_project("other.scene"), scene);
  g_tests.check(call(pipeline, "scene_open assets/other.scene").ok &&
                    call(pipeline, "entity_get 3640429360").ok &&
                    printed("{\"persistentId\":3640429360,"),
                "entity_get prints the entity with it");
  g_tests.check(
      call(pipeline, "entity_set 3640429360 {\"name\":\"Renamed\"}").ok &&
          world_has("Renamed") && !world_has("EntityC"),
      "entity_set changes it");
  g_tests.check(call(pipeline, "entity_delete 3640429360").ok &&
                    !world_has("Renamed"),
                "entity_delete deletes it");
  g_tests.check(refused(call(pipeline, "entity_get 4294967296"), "not a valid"),
                "an id past the range is refused");
}

void run_checks(engine::EnginePipeline &pipeline) {
  ed::scene_document_arm_startup_scene();
  ed::scene_document_open_startup_scene();
  g_tests.check(open_and_clean("main.scene") && world_has("EntityA"),
                "the project opens on its startup scene");
  check_open_is_the_document(pipeline);
  check_unsaved_changes(pipeline);
  check_edit_in_progress(pipeline);
  check_save_is_the_document(pipeline);
  check_untitled(pipeline);
  check_play(pipeline);
  check_stop_pending(pipeline);
  check_paused(pipeline);
  check_save_reports(pipeline);
  check_refused_open(pipeline);
  check_every_id(pipeline);
  ed::stop_play_mode();
  g_tests.check(pipeline.execute_frame(), "the last frame runs");
}

/// The editor's own bridge without the callbacks that need its window.
rt::EditorBridge windowless(const rt::EditorBridge &editor) {
  rt::EditorBridge bridge = editor;
  bridge.initialize = nullptr;
  bridge.shutdown = nullptr;
  bridge.new_frame = nullptr;
  bridge.render = nullptr;
  bridge.process_event = nullptr;
  bridge.wants_capture_keyboard = nullptr;
  bridge.wants_capture_mouse = nullptr;
  bridge.handle_quit_request = nullptr;
  bridge.scene_view = nullptr;
  bridge.game_view_visible = nullptr;
  bridge.write_recovery_copy = nullptr;
  bridge.game_has_focus = nullptr;
  bridge.present_loading = nullptr;
  return bridge;
}

/// Bootstraps the engine on the project and runs the checks.
void run_engine() {
  const rt::EditorBridge *editor = rt::editor_bridge();
  if (editor == nullptr) {
    g_tests.fail("the editor registers its bridge");
    return;
  }
  const rt::EditorBridge bridge = windowless(*editor);
  rt::set_editor_bridge(&bridge);
  engine::EngineConfig config{};
  config.core.platform.headless = true;
  config.assetMount = "assets";
  config.assetRoot = kProject;
  const std::string engineRoot = engine::tests::engine_root_path();
  config.engineRoot = engineRoot.c_str();
  config.editorAssetRoot = kProject;
  config.editorScenePath = "assets/main.scene";
  config.projectFile = kProjectFile;
  if (!engine::bootstrap(config)) {
    g_tests.fail("bootstrap");
  } else {
    engine::EnginePipeline pipeline;
    if (!ed::register_action_commands() || !pipeline.initialize(0U)) {
      g_tests.fail("initialize the pipeline");
    } else {
      run_checks(pipeline);
    }
    pipeline.teardown();
    engine::shutdown();
  }
  rt::set_editor_bridge(editor);
}

} // namespace

int main() {
  std::error_code ec{};
  fs::remove_all(kProject, ec);
  fs::create_directories(kProject, ec);
  write_text(in_project("main.scene"), scene_text("AB"));
  write_text(in_project("other.scene"), scene_text("C"));
  write_text(kProjectFile,
             "{\"schemaVersion\": 1, \"identity\": {\"name\": \"two\", "
             "\"organisation\": \"\", \"version\": \"0.1.0\", \"guid\": "
             "\"c5cda74e-ce67-4632-a344-63e526219f0e\", \"engine\": "
             "\"0.1.0\"}, \"roots\": {\"content\": "
             "\"editor_agent_scene_project\", \"cache\": \".cache\"}, "
             "\"scenes\": [\"assets/main.scene\"], \"startupScene\": "
             "\"assets/main.scene\"}\n");
  engine::tests::RecentScenesGuard recent;
  if (!recent.arm("editor_agent_scene_recent")) {
    g_tests.fail("route Recent Scenes to a scratch directory");
    return g_tests.finish("editor agent scene tests");
  }
  run_engine();
  g_tests.check(recent.disarm(), "the real recent-scenes file is untouched");
  fs::remove_all(kProject, ec);
  fs::remove(kProjectFile, ec);
  fs::remove_all("editor_agent_scene_recent", ec);
  return g_tests.finish("editor agent scene tests");
}
