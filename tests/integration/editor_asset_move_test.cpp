// Verifies the editor's Move end to end (#150, #1606, #1608): with an
// editor bridge published and the production pipeline running headless,
// the asset_move console command moves a cooked glTF source to another
// folder through the real asset packer, and the session follows without a
// restart. The mesh keeps the id it was loaded under, its identity now
// answers at the new path, the loaded mesh keeps serving, nothing is
// recooked, and a reimport of the moved source reaches the loaded mesh, so
// the renderer's entry followed the move too. A script, which a scene and
// the project file name by its path, moves with both rewritten to its new
// path and every other byte kept; when the project file cannot be
// written, the scene is put back and the script moved back, which is
// skipped for a user no permission stops, as root is. A folder
// moves the same way, rewriting what names anything in it. Moves that
// would break something are refused with nothing changed: a path leaving
// the project, nothing at the path, and a rename into another folder
// (engine_integration_editor_asset_rename covers a rename in place). Each
// wait is a bounded
// harness timeout; no elapsed time is asserted.

#include <cstdint>
#include <cstring>
#include <filesystem>
#include <fstream>
#include <iterator>
#include <memory>
#include <new>
#include <string>
#include <system_error>

#include "../unit/editor_scene_document_fixture.h"
#include "editor_asset_move.h"
#include "editor_reimport.h"
#include "editor_scene_document.h"
#include "editor_session.h"
#include "engine/content/asset_identity.h"
#include "engine/content/asset_sidecar.h"
#include "engine/core/atomic_file.h"
#include "engine/core/console.h"
#include "engine/core/platform.h"
#include "engine/editor/editor.h"
#include "engine/engine.h"
#include "engine/runtime/editor_asset_service.h"
#include "engine/runtime/editor_bridge.h"
#include "engine/runtime/engine_pipeline.h"
#include "engine/runtime/world.h"

#include "../asset_root.h"
#include "../environment.h"
#include "../test_harness.h"
#include "../tool_run.h"
#include "cooked_mesh_project.h"

#ifndef ENGINE_TEST_ASSET_PACKER
#error "ENGINE_TEST_ASSET_PACKER names the asset packer"
#endif
#ifndef ENGINE_TEST_SOURCE_GLTF
#error "ENGINE_TEST_SOURCE_GLTF names the glTF the test cooks"
#endif

namespace {

namespace fs = std::filesystem;
using engine::editor::ReimportJob;
using engine::editor::ReimportQueue;
using engine::editor::ReimportState;

engine::tests::TestContext g_tests{};

constexpr const char *kProject = "editor_asset_move_project";
constexpr const char *kSource = "editor_asset_move_project/props/prop.gltf";
constexpr const char *kMoved = "editor_asset_move_project/art/prop.gltf";
constexpr const char *kScript = "editor_asset_move_project/props/hop.lua";
constexpr const char *kScene = "editor_asset_move_project/level.scene";
constexpr const char *kProjectFolder = "editor_asset_move_locked";
constexpr const char *kProjectFile = "editor_asset_move_locked/game.project";

/// A scene naming the script by its path, as a value (rewritten) and as a
/// key and inside a longer string (kept), in `folder`.
std::string scene_naming(const char *folder) {
  return std::string("{\n  \"assets/props/hop.lua\": \"a key\",\n"
                     "  \"entities\": [{\"components\": {\"ScriptComponent\": "
                     "{\"behaviours\": [{\"script\": \"assets/") +
         folder +
         "/hop.lua\"}]}}}],\n"
         "  \"note\": \"assets/props/hop.luac\"\n}\n";
}

/// A project file naming the script and the scene by their paths.
std::string project_naming(const char *folder) {
  return std::string("{\n  \"mainScript\": \"assets/") + folder +
         "/hop.lua\",\n  \"startupScene\": \"assets/level.scene\"\n}\n";
}

void write_text(const fs::path &path, const std::string &text) {
  std::ofstream out(path, std::ios::binary | std::ios::trunc);
  out << text;
}

/// Makes the project file unwritable, or writable again: read-only on
/// Windows, where a replace onto a read-only file fails, and its folder
/// too elsewhere, where a rename needs a writable folder.
void lock_project_file(bool locked) {
  const fs::perms write = fs::perms::owner_write | fs::perms::group_write |
                          fs::perms::others_write;
  const fs::perm_options how =
      locked ? fs::perm_options::remove : fs::perm_options::add;
  std::error_code ec{};
  fs::permissions(kProjectFile, write, how, ec);
#if !defined(_WIN32)
  fs::permissions(kProjectFolder, write, how, ec);
#endif
}

bool bridge_is_playing() noexcept { return false; }
bool bridge_is_paused() noexcept { return false; }

std::string read_bytes(const fs::path &path) {
  std::ifstream in(path, std::ios::binary);
  return std::string((std::istreambuf_iterator<char>(in)),
                     std::istreambuf_iterator<char>());
}

/// Runs `line` on the console and returns its result.
engine::core::ConsoleResult run(const std::string &line) {
  engine::core::ConsoleResult result{};
  static_cast<void>(engine::core::console_execute(line.c_str(), &result));
  return result;
}

/// The identity the cook gave the prop's mesh.
engine::core::AssetRef mesh_ref() {
  engine::content::AssetSidecar sidecar{};
  if (engine::content::read_asset_sidecar(kSource, &sidecar) !=
      engine::content::SidecarReadResult::Ok) {
    return engine::core::AssetRef{};
  }
  return engine::core::AssetRef{sidecar.guid,
                                engine::content::asset_local_id("mesh")};
}

/// The loaded mesh `id`'s half extents; false when it is not loaded.
bool half_extents(std::uint64_t id, engine::math::Vec3 *out) {
  engine::math::Vec3 center{};
  return engine::runtime::editor_mesh_local_bounds(id, &center, out);
}

/// The catalogued path of asset `id`, or "".
std::string display_path(std::uint64_t id) {
  char path[260] = {};
  return engine::runtime::editor_asset_display_path(id, path, sizeof(path))
             ? std::string(path)
             : std::string();
}

/// Every file under the project, sorted, so a refusal can show it changed
/// nothing.
std::string project_tree() {
  std::string listing;
  std::error_code ec{};
  for (fs::recursive_directory_iterator it(kProject, ec), end;
       !ec && (it != end); it.increment(ec)) {
    listing += it->path().generic_string() + "\n";
  }
  return listing;
}

void check_refusals() {
  const std::string before = project_tree();
  const engine::core::ConsoleResult leaving =
      run("asset_move ../editor_asset_move_project/props/prop.gltf "
          "editor_asset_move_project/prop.gltf");
  const engine::core::ConsoleResult missing =
      run("asset_move editor_asset_move_project/props/none.gltf "
          "editor_asset_move_project/art/none.gltf");
  const engine::core::ConsoleResult rename =
      run(std::string("asset_move ") + kSource +
          " editor_asset_move_project/art/renamed.gltf");
  g_tests.check(!leaving.ok, "a path leaving the project is refused");
  g_tests.check(!missing.ok, "a path with nothing at it is refused");
  g_tests.check(!rename.ok &&
                    (std::strstr(rename.error, "refused to move") != nullptr),
                "a rename is refused with the packer's reason");
  g_tests.check(project_tree() == before, "no refusal changed a file");
}

/// Runs the move `line` of the script with the project file unwritable: it
/// is refused, and everything it had done is put back.
void check_blocked_move(const std::string &line, std::uint64_t id) {
  const std::string contents = project_naming("props");
  lock_project_file(true);
  // Permissions stop no one who may write anything, as root may.
  const bool locked = !engine::core::atomic_write_file(
      kProjectFile, contents.data(), contents.size());
  const engine::core::ConsoleResult blocked =
      locked ? run(line) : engine::core::ConsoleResult{};
  lock_project_file(false);
  if (!locked) {
    g_tests.skip("a document that cannot be written puts back the ones "
                 "written: this user may write anything");
    return;
  }
  g_tests.check(
      !blocked.ok &&
          (std::strstr(blocked.error, "could not be written") != nullptr) &&
          fs::exists(kScript) &&
          !fs::exists(fs::path(kProject) / "art" / "hop.lua") &&
          (read_bytes(kScene) == scene_naming("props")) &&
          (read_bytes(kProjectFile) == project_naming("props")),
      "a document that cannot be written puts back the ones written and "
      "moves the files back");
  g_tests.check(
      engine::runtime::editor_asset_id_for_path("assets/props/hop.lua") == id,
      "after it, the script still answers at its old path");
}

/// Moves the script, which the scene and the project file name by path:
/// first with the project file unwritable, which puts everything back,
/// then for real.
void check_script_move() {
  const std::uint64_t id =
      engine::runtime::editor_asset_id_for_path("assets/props/hop.lua");
  const std::string line = std::string("asset_move ") + kScript +
                           " editor_asset_move_project/art/hop.lua";
  check_blocked_move(line, id);

  const engine::core::ConsoleResult moved = run(line);
  g_tests.check(moved.ok && !fs::exists(kScript) &&
                    fs::exists(fs::path(kProject) / "art" / "hop.lua"),
                "a script named by its path moves");
  g_tests.check(read_bytes(kScene) == scene_naming("art"),
                "the scene naming it now names its new path, every other "
                "byte kept");
  g_tests.check(read_bytes(kProjectFile) == project_naming("art"),
                "the project file naming it now names its new path");
  g_tests.check(
      engine::runtime::editor_asset_id_for_path("assets/art/hop.lua") == id,
      "the script keeps its id at its new path");
}

constexpr const char *kOpenScene = "editor_asset_move_project/open.scene";

/// How many entities of the open world name the script at `path`.
std::size_t entities_naming(const char *path) {
  const engine::runtime::World *world = engine::editor::editor_session().world;
  std::size_t count = 0U;
  if (world != nullptr) {
    world->for_each_alive([&](engine::runtime::Entity entity) {
      engine::runtime::ScriptComponent component{};
      if (world->get_script_component(entity, &component) &&
          (engine::runtime::find_script_behaviour(component, path) <
           engine::runtime::kMaxScriptBehaviours)) {
        ++count;
      }
    });
  }
  return count;
}

/// Adds an entity whose script component names `path`.
bool add_scripted_entity(engine::runtime::World &world, const char *path) {
  const engine::runtime::Entity entity = world.create_scene_object();
  engine::runtime::ScriptComponent list{};
  return (entity != engine::runtime::kInvalidEntity) &&
         engine::runtime::script_behaviour_append(&list, path) &&
         world.add_script_component(entity, list);
}

/// The open scene names the script, one entity on disk and one only in
/// unsaved changes: moving the script saves it, rewrites it and reopens
/// it, and moving the scene's own file reopens it from there.
void check_open_scene(engine::runtime::World &world) {
  engine::editor::editor_set_world(&world);
  const bool opened = add_scripted_entity(world, "assets/models/hop.lua") &&
                      engine::editor::perform_scene_save_as(kOpenScene) &&
                      add_scripted_entity(world, "assets/models/hop.lua");
  engine::editor::editor_session().document.unrecordedEdit = true;
  const engine::core::ConsoleResult script =
      run("asset_move editor_asset_move_project/models/hop.lua "
          "editor_asset_move_project/props/hop.lua");
  g_tests.check(opened && script.ok &&
                    (entities_naming("assets/props/hop.lua") == 2U) &&
                    (entities_naming("assets/models/hop.lua") == 0U) &&
                    !engine::editor::scene_document_is_dirty(),
                "an open scene naming a moved script, saved edits and "
                "unsaved ones, is saved, rewritten and reopened");
  const engine::core::ConsoleResult scene =
      run(std::string("asset_move ") + kOpenScene +
          " editor_asset_move_project/models/open.scene");
  const std::string path = engine::editor::scene_document_path();
  g_tests.check(scene.ok && fs::exists(fs::path(kProject) / "models" /
                                       "open.scene") &&
                    (path.size() >= 17U) &&
                    (path.compare(path.size() - 17U, 17U,
                                  "models/open.scene") == 0) &&
                    (entities_naming("assets/props/hop.lua") == 2U),
                "an open scene whose own file moves is reopened from there");
  engine::editor::editor_set_world(nullptr);
}

/// Reimports the moved source at scale 2 and returns whether it finished.
bool reimport_moved(engine::EnginePipeline &pipeline, ReimportQueue &queue) {
  engine::content::AssetSidecar sidecar{};
  if (engine::content::read_asset_sidecar(kMoved, &sidecar) !=
      engine::content::SidecarReadResult::Ok) {
    return false;
  }
  sidecar.hasMeshImport = true;
  sidecar.meshImport.scaleFactor = 2.0F;
  const auto id =
      engine::content::write_asset_sidecar(kMoved, sidecar)
          ? queue.request(kMoved)
          : std::unexpected(engine::editor::ReimportRefusal::NoSuchSource);
  return id.has_value() &&
         engine::tests::run_frames_until(
             pipeline,
             [&queue]() {
               static_cast<void>(
                   queue.update(engine::core::platform_ticks_ns()));
             },
             [&queue, &id]() {
               const ReimportJob *job = queue.find(*id);
               return (job != nullptr) &&
                      (job->state == ReimportState::Succeeded);
             });
}

void run_checks(engine::EnginePipeline &pipeline, ReimportQueue &queue) {
  const engine::core::AssetRef ref = mesh_ref();
  const std::uint64_t id =
      engine::runtime::editor_request_mesh_asset("assets/props/prop.mesh");
  engine::math::Vec3 first{};
  g_tests.check((id != 0U) && (engine::runtime::editor_asset_id(ref) == id),
                "the cooked mesh is requested under its identity's id");
  g_tests.check(engine::tests::run_frames_until(
                    pipeline, [&]() { return half_extents(id, &first); }),
                "the cooked mesh loads");
  check_refusals();

  const std::string stamp =
      read_bytes(engine::tests::prop_file(kProject, "prop.mesh.cookstamp"));
  const engine::core::ConsoleResult moved =
      run(std::string("asset_move ") + kSource + " " + kMoved);
  g_tests.check(moved.ok &&
                    (moved.type == engine::core::ConsoleValueType::Integer) &&
                    (moved.integer >= 1),
                "asset_move moves the source and reports what moved");
  g_tests.check((engine::runtime::editor_asset_id(ref) == id) &&
                    (display_path(id) == "assets/art/prop.mesh") &&
                    (engine::runtime::editor_asset_id_for_path(
                         "assets/art/prop.mesh") == id),
                "the mesh keeps its id, and its identity and new path both "
                "answer with it");
  g_tests.check(
      engine::runtime::editor_asset_id_for_path("assets/props/prop.mesh") != id,
      "the path it left no longer answers with its id");
  g_tests.check(
      read_bytes(fs::path(kProject) / "art" / "prop.mesh.cookstamp") == stamp,
      "the move recooked nothing: the stamp is byte for byte");
  engine::math::Vec3 kept{};
  g_tests.check(engine::tests::run_poll_sweeps(pipeline) &&
                    half_extents(id, &kept) && (kept.x == first.x) &&
                    (kept.y == first.y) && (kept.z == first.z),
                "the loaded mesh keeps serving through the hot-reload poll");

  // The renderer's entry followed: a cook at the new path reaches it.
  g_tests.check(reimport_moved(pipeline, queue),
                "the moved source reimports at its new path");
  engine::math::Vec3 scaled{};
  g_tests.check(
      engine::tests::run_frames_until(pipeline,
                                      [&]() {
                                        return half_extents(id, &scaled) &&
                                               (scaled.x == 2.0F * first.x);
                                      }),
      "the reimport at the new path replaces the loaded mesh");

  check_script_move();

  const engine::core::ConsoleResult folder =
      run("asset_move editor_asset_move_project/art "
          "editor_asset_move_project/models");
  g_tests.check(folder.ok && (folder.integer >= 1) &&
                    (display_path(id) == "assets/models/prop.mesh") &&
                    (engine::runtime::editor_asset_id(ref) == id),
                "a folder moves, and the mesh in it keeps its id");
  g_tests.check((read_bytes(kScene) == scene_naming("models")) &&
                    (read_bytes(kProjectFile) == project_naming("models")),
                "a folder move rewrites what names anything in it");

  engine::tests::RecentScenesGuard recent;
  std::unique_ptr<engine::runtime::World> world(
      new (std::nothrow) engine::runtime::World());
  if ((world == nullptr) || !recent.arm("editor_asset_move_recent")) {
    g_tests.fail("set up an open scene");
    return;
  }
  check_open_scene(*world);
  g_tests.check(recent.disarm(), "the real recent-scenes file is untouched");
}

/// Bootstraps the engine on the project and runs the checks.
void run_engine() {
  engine::runtime::EditorBridge bridge{};
  bridge.is_playing = &bridge_is_playing;
  bridge.is_paused = &bridge_is_paused;
  engine::runtime::set_editor_bridge(&bridge);
  engine::EngineConfig config{};
  config.core.platform.headless = true;
  config.assetMount = "assets";
  config.assetRoot = kProject;
  const std::string engineRoot = engine::tests::engine_root_path();
  config.engineRoot = engineRoot.c_str();
  config.editorAssetRoot = kProject;
  config.editorScenePath = "editor_asset_move_missing.scene";
  config.projectFile = kProjectFile;
  if (!engine::bootstrap(config)) {
    g_tests.fail("bootstrap");
  } else {
    std::unique_ptr<ReimportQueue> queue(new (std::nothrow) ReimportQueue());
    engine::EnginePipeline pipeline;
    if ((queue == nullptr) ||
        !engine::editor::register_asset_move_command(queue.get())) {
      g_tests.fail("register the move command");
    } else if (!pipeline.initialize(0U)) {
      g_tests.fail("initialize the pipeline");
    } else {
      run_checks(pipeline, *queue);
    }
    if (queue != nullptr) {
      queue->finish(engine::editor::kReimportShutdownWaitNs);
    }
    static_cast<void>(
        engine::core::console_unregister("asset_move", queue.get()));
    pipeline.teardown();
    engine::shutdown();
  }
  engine::runtime::set_editor_bridge(nullptr);
}

} // namespace

int main() {
  static_cast<void>(engine::tests::set_environment("ENGINE_ASSET_PACKER",
                                                   ENGINE_TEST_ASSET_PACKER));
  const bool written =
      engine::tests::write_prop_project(kProject, ENGINE_TEST_SOURCE_GLTF);
  // The folder the prop moves into; a move needs it to exist, as Unity's
  // AssetDatabase.MoveAsset does.
  std::error_code made{};
  fs::create_directories(fs::path(kProject) / "art", made);
  fs::create_directories(kProjectFolder, made);
  write_text(kScript, "return {}\n");
  write_text(kScene, scene_naming("props"));
  write_text(kProjectFile, project_naming("props"));
  if (!written ||
      (engine::tests::run_tool(
           {ENGINE_TEST_ASSET_PACKER, "--init-meta", kProject}) != 0) ||
      (engine::tests::run_tool(
           {ENGINE_TEST_ASSET_PACKER,
            engine::tests::prop_file(kProject, "prop.gltf").string(),
            engine::tests::prop_file(kProject, "prop.mesh").string()}) != 0)) {
    g_tests.fail("write and cook the project");
    return g_tests.finish("editor asset move tests");
  }
  run_engine();
  std::error_code ec{};
  fs::remove_all(kProject, ec);
  fs::remove_all(kProjectFolder, ec);
  fs::remove_all("editor_asset_move_recent", ec);
  return g_tests.finish("editor asset move tests");
}
