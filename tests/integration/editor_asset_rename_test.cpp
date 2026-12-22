// Verifies the editor's Rename end to end (#150): with an editor bridge
// published and the production pipeline running headless, asset_move
// given a new name in the same folder renames a cooked glTF source
// through the real asset packer, which cooks it again under the new name,
// and the session follows without a restart. The mesh keeps the id it was
// loaded under, its identity (the source's GUID and the output's local
// id) answers at the renamed output, the loaded mesh keeps serving, a
// reimport of the renamed source reaches it, and the scene naming the old
// output by path names the new one. A script and a folder rename the
// same way. A rename whose cook fails, or that changes the extension,
// changes nothing; a name holding a folder is no name. Each wait is a
// bounded harness timeout; no elapsed time is asserted.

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

constexpr const char *kProject = "editor_asset_rename_project";
constexpr const char *kSource = "editor_asset_rename_project/props/prop.gltf";
constexpr const char *kRenamed = "editor_asset_rename_project/props/crate.gltf";
constexpr const char *kScene = "editor_asset_rename_project/level.scene";

/// A scene naming the mesh `mesh` and the script `script` by path.
std::string scene_naming(const char *mesh, const char *script) {
  return std::string("{\n  \"entities\": [{\"mesh\": \"assets/") + mesh +
         "\", \"script\": \"assets/" + script + "\"}]\n}\n";
}

void write_text(const fs::path &path, const std::string &text) {
  std::ofstream out(path, std::ios::binary | std::ios::trunc);
  out << text;
}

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

void check_names() {
  char out[64] = {};
  g_tests.check(engine::editor::asset_rename_destination(
                    "a/props/prop.gltf", "crate.gltf", out, sizeof(out)) &&
                    (std::strcmp(out, "a/props/crate.gltf") == 0),
                "a name renames in the entry's folder");
  const char *const refused[] = {"", ".", "..", "art/crate.gltf",
                                 "art\\crate.gltf"};
  bool none = true;
  for (const char *name : refused) {
    none = none && !engine::editor::asset_rename_destination(
                       "a/props/prop.gltf", name, out, sizeof(out));
  }
  g_tests.check(none, "an empty, dot or folder-holding name is no name");
  char small[8] = {};
  g_tests.check(!engine::editor::asset_rename_destination(
                    "a/props/prop.gltf", "crate.gltf", small, sizeof(small)),
                "a destination that does not fit is refused");
}

/// A rename that changes the extension, and one whose cook fails (the
/// buffer the glTF reads is away), change nothing.
void check_refusals() {
  const std::string before = project_tree();
  const engine::core::ConsoleResult extension =
      run(std::string("asset_move ") + kSource +
          " editor_asset_rename_project/props/prop.glb");
  g_tests.check(
      !extension.ok &&
          (std::strstr(extension.error, "keeps the extension") != nullptr),
      "a rename that changes the extension is refused");
  g_tests.check(project_tree() == before, "the refusal changed no file");

  const fs::path buffer = engine::tests::prop_file(kProject, "prop.bin");
  const fs::path away = fs::path(kProject) / "prop.bin.away";
  std::error_code ec{};
  fs::rename(buffer, away, ec);
  const std::string stashed = project_tree();
  const engine::core::ConsoleResult failed =
      run(std::string("asset_move ") + kSource + " " + kRenamed);
  g_tests.check(!ec && !failed.ok &&
                    (std::strstr(failed.error, "did not cook") != nullptr) &&
                    (project_tree() == stashed),
                "a rename whose cook fails changes nothing and says so");
  fs::rename(away, buffer, ec);
}

/// Reimports the renamed source at scale 2 and returns whether it
/// finished.
bool reimport_renamed(engine::EnginePipeline &pipeline, ReimportQueue &queue) {
  engine::content::AssetSidecar sidecar{};
  if (engine::content::read_asset_sidecar(kRenamed, &sidecar) !=
      engine::content::SidecarReadResult::Ok) {
    return false;
  }
  sidecar.hasMeshImport = true;
  sidecar.meshImport.scaleFactor = 2.0F;
  const auto id =
      engine::content::write_asset_sidecar(kRenamed, sidecar)
          ? queue.request(kRenamed)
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

/// Renames the cooked source and checks the session followed.
void check_source_rename(engine::EnginePipeline &pipeline, std::uint64_t id,
                         const engine::core::AssetRef &ref,
                         const engine::math::Vec3 &first) {
  const engine::core::ConsoleResult renamed =
      run(std::string("asset_move ") + kSource + " " + kRenamed);
  g_tests.check(renamed.ok && (renamed.integer >= 1),
                "asset_move renames the source in its folder");
  g_tests.check(
      fs::exists(kRenamed) &&
          fs::exists(
              engine::tests::prop_file(kProject, "crate.mesh.cookstamp")) &&
          fs::exists(engine::tests::prop_file(kProject, "prop.bin")) &&
          !fs::exists(kSource) &&
          !fs::exists(engine::tests::prop_file(kProject, "prop.mesh")) &&
          !fs::exists(
              engine::tests::prop_file(kProject, "prop.mesh.cookstamp")),
      "the source is cooked under its new name and the old "
      "cooked set is gone; the buffer it reads stays");
  g_tests.check((engine::runtime::editor_asset_id(ref) == id) &&
                    (display_path(id) == "assets/props/crate.mesh") &&
                    (engine::runtime::editor_asset_id_for_path(
                         "assets/props/crate.mesh") == id),
                "the mesh keeps its id, and its identity and new path both "
                "answer with it");
  g_tests.check(read_bytes(kScene) ==
                    scene_naming("props/crate.mesh", "props/hop.lua"),
                "the scene naming the old output by path names the new one");
  engine::math::Vec3 kept{};
  g_tests.check(engine::tests::run_poll_sweeps(pipeline) &&
                    half_extents(id, &kept) && (kept.x == first.x) &&
                    (kept.y == first.y) && (kept.z == first.z),
                "the loaded mesh keeps serving through the hot-reload poll");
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
  check_names();
  check_refusals();
  check_source_rename(pipeline, id, ref, first);

  // The renderer's entry followed: a cook of the renamed source reaches it.
  g_tests.check(reimport_renamed(pipeline, queue),
                "the renamed source reimports");
  engine::math::Vec3 scaled{};
  g_tests.check(
      engine::tests::run_frames_until(pipeline,
                                      [&]() {
                                        return half_extents(id, &scaled) &&
                                               (scaled.x == 2.0F * first.x);
                                      }),
      "the reimport of the renamed source replaces the loaded mesh");

  const std::uint64_t script =
      engine::runtime::editor_asset_id_for_path("assets/props/hop.lua");
  const engine::core::ConsoleResult scripted =
      run("asset_move editor_asset_rename_project/props/hop.lua "
          "editor_asset_rename_project/props/jump.lua");
  g_tests.check(scripted.ok &&
                    (read_bytes(kScene) ==
                     scene_naming("props/crate.mesh", "props/jump.lua")) &&
                    (engine::runtime::editor_asset_id_for_path(
                         "assets/props/jump.lua") == script),
                "a renamed script keeps its id and the scene names it");

  const engine::core::ConsoleResult folder =
      run("asset_move editor_asset_rename_project/props "
          "editor_asset_rename_project/models");
  g_tests.check(folder.ok && (display_path(id) == "assets/models/crate.mesh") &&
                    (engine::runtime::editor_asset_id(ref) == id) &&
                    (read_bytes(kScene) ==
                     scene_naming("models/crate.mesh", "models/jump.lua")),
                "a renamed folder keeps the ids in it and the scene follows");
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
  config.editorScenePath = "editor_asset_rename_missing.scene";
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
  set_packer_env(ENGINE_TEST_ASSET_PACKER);
  const bool written =
      engine::tests::write_prop_project(kProject, ENGINE_TEST_SOURCE_GLTF);
  write_text(engine::tests::prop_file(kProject, "hop.lua"), "return {}\n");
  write_text(kScene, scene_naming("props/prop.mesh", "props/hop.lua"));
  if (!written ||
      (engine::tests::run_tool(
           {ENGINE_TEST_ASSET_PACKER, "--init-meta", kProject}) != 0) ||
      (engine::tests::run_tool(
           {ENGINE_TEST_ASSET_PACKER,
            engine::tests::prop_file(kProject, "prop.gltf").string(),
            engine::tests::prop_file(kProject, "prop.mesh").string()}) != 0)) {
    g_tests.fail("write and cook the project");
    return g_tests.finish("editor asset rename tests");
  }
  run_engine();
  std::error_code ec{};
  fs::remove_all(kProject, ec);
  return g_tests.finish("editor asset rename tests");
}
