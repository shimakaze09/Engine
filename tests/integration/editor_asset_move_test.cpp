// Verifies the editor's Move end to end (#150, #1606): with an editor
// bridge published and the production pipeline running headless, the
// asset_move console command moves a cooked glTF source to another folder
// through the real asset packer, and the session follows without a
// restart. The mesh keeps the id it was loaded under, its identity now
// answers at the new path, the loaded mesh keeps serving, nothing is
// recooked, and a reimport of the moved source reaches the loaded mesh, so
// the renderer's entry followed the move too. A folder moves the same way.
// Moves that would break something are refused with nothing changed: a
// path leaving the project, nothing at the path, a rename, and a script,
// which Lua names by its path. Each wait is a bounded harness timeout; no
// elapsed time is asserted.

#include <cstdint>
#include <cstdlib>
#include <cstring>
#include <filesystem>
#include <fstream>
#include <iterator>
#include <memory>
#include <new>
#include <string>
#include <system_error>

#include "editor_asset_move.h"
#include "editor_reimport.h"
#include "engine/content/asset_identity.h"
#include "engine/content/asset_sidecar.h"
#include "engine/core/console.h"
#include "engine/core/platform.h"
#include "engine/engine.h"
#include "engine/runtime/editor_asset_service.h"
#include "engine/runtime/editor_bridge.h"
#include "engine/runtime/engine_pipeline.h"

#include "../asset_root.h"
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

bool bridge_is_playing() noexcept { return false; }
bool bridge_is_paused() noexcept { return false; }

void set_packer_env(const char *value) {
#if defined(_WIN32)
  static_cast<void>(_putenv_s("ENGINE_ASSET_PACKER", value));
#else
  static_cast<void>(setenv("ENGINE_ASSET_PACKER", value, 1));
#endif
}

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
  const engine::core::ConsoleResult script =
      run(std::string("asset_move ") + kScript +
          " editor_asset_move_project/art/hop.lua");
  g_tests.check(!leaving.ok, "a path leaving the project is refused");
  g_tests.check(!missing.ok, "a path with nothing at it is refused");
  g_tests.check(!rename.ok &&
                    (std::strstr(rename.error, "refused to move") != nullptr),
                "a rename is refused with the packer's reason");
  g_tests.check(!script.ok &&
                    (std::strstr(script.error, "named by its path") != nullptr),
                "a script, which Lua names by its path, is refused");
  g_tests.check(project_tree() == before, "no refusal changed a file");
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

  const engine::core::ConsoleResult folder =
      run("asset_move editor_asset_move_project/art "
          "editor_asset_move_project/models");
  g_tests.check(folder.ok && (folder.integer >= 1) &&
                    (display_path(id) == "assets/models/prop.mesh") &&
                    (engine::runtime::editor_asset_id(ref) == id),
                "a folder moves, and the mesh in it keeps its id");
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
  if (!engine::bootstrap(config)) {
    g_tests.fail("bootstrap");
  } else {
    std::unique_ptr<ReimportQueue> queue(new (std::nothrow) ReimportQueue());
    engine::EnginePipeline pipeline;
    if ((queue == nullptr) || !engine::editor::register_asset_move_command()) {
      g_tests.fail("register the move command");
    } else if (!pipeline.initialize(0U)) {
      g_tests.fail("initialize the pipeline");
    } else {
      run_checks(pipeline, *queue);
    }
    if (queue != nullptr) {
      queue->finish(engine::editor::kReimportShutdownWaitNs);
    }
    static_cast<void>(engine::core::console_unregister("asset_move", nullptr));
    pipeline.teardown();
    engine::shutdown();
  }
  engine::runtime::set_editor_bridge(nullptr);
}

} // namespace

int main() {
  set_packer_env(ENGINE_TEST_ASSET_PACKER);
  const bool written =
      engine::tests::write_prop_project(kProject, ENGINE_TEST_SOURCE_GLTF);
  // The folder the prop moves into; a move needs it to exist, as Unity's
  // AssetDatabase.MoveAsset does.
  std::error_code made{};
  fs::create_directories(fs::path(kProject) / "art", made);
  {
    std::ofstream script(kScript, std::ios::binary);
    script << "return {}\n";
  }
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
  return g_tests.finish("editor asset move tests");
}
