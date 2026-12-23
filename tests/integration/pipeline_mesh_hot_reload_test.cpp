// Verifies mesh hot reload through the production pipeline (#953's mesh
// part, the reload #150's Reimport relies on): a glTF cooked by the real
// asset packer loads; recooking it with a new scale factor reaches the
// loaded mesh without a restart, its bounds exactly doubled, and so does a
// recook that lands before the poll has looked at the mesh; a mesh whose
// files were moved away and back stays in use without an error (#1652);
// and a cooked mesh replaced by bytes its stamp does not certify keeps the
// previous mesh serving. Headless, on the null render device, with an editor
// bridge published so the hot-reload stage polls. The poll runs on a
// wall-clock interval, so each wait is a bounded harness timeout; no
// elapsed time is asserted.

#include <cstdio>
#include <filesystem>
#include <fstream>
#include <string>
#include <system_error>

#include "engine/core/logging.h"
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

engine::tests::TestContext g_tests{};

constexpr const char *kProject = "pipeline_mesh_hot_reload_project";
constexpr const char *kMeshPath = "assets/props/prop.mesh";

fs::path project_file(const char *name) {
  return engine::tests::prop_file(kProject, name);
}

/// Cooks prop.gltf into prop.mesh with the production packer.
bool cook() {
  const std::string source = project_file("prop.gltf").string();
  const std::string output = project_file("prop.mesh").string();
  return engine::tests::run_tool(
             {ENGINE_TEST_ASSET_PACKER, source, output}) == 0;
}

bool author_scale(float scale) {
  return engine::tests::author_prop_scale(kProject, scale);
}

bool bump(const char *name) {
  return engine::tests::bump_prop_file(kProject, name);
}

bool bridge_is_playing() noexcept { return false; }
bool bridge_is_paused() noexcept { return false; }

template <typename Done>
bool run_until(engine::EnginePipeline &pipeline, Done done) {
  return engine::tests::run_frames_until(pipeline, done);
}

bool run_sweeps(engine::EnginePipeline &pipeline) {
  return engine::tests::run_poll_sweeps(pipeline);
}

/// The loaded mesh's half extents; false when it is not loaded.
bool half_extents(engine::math::Vec3 *out) {
  engine::math::Vec3 center{};
  return engine::runtime::editor_mesh_local_bounds(
      engine::content::make_asset_id_from_path(kMeshPath), &center, out);
}

/// Counts the errors logged while it is registered.
void count_error(engine::core::LogLevel level, const char *, const char *text,
                 void *userData) noexcept {
  if (level == engine::core::LogLevel::Error) {
    std::fprintf(stderr, "logged: %s\n", text);
    ++*static_cast<int *>(userData);
  }
}

/// Renames the files of the cooked mesh `from` to those of `to`.
bool rename_cooked(const std::string &from, const std::string &to) {
  std::error_code ec{};
  for (const char *suffix : {".mesh", ".mesh.cookmeta", ".mesh.cookstamp"}) {
    fs::rename(project_file((from + suffix).c_str()),
               project_file((to + suffix).c_str()), ec);
    if (ec) {
      return false;
    }
  }
  return true;
}

/// EXPECTATION (#1652): a mesh whose files are gone stays in use, and one
/// that is back as it was is not loaded again. On base the missing files
/// counted as a new cook, and loading them failed with two errors.
void check_moved_away(engine::EnginePipeline &pipeline) {
  engine::math::Vec3 before{};
  engine::math::Vec3 after{};
  int errors = 0;
  g_tests.check(half_extents(&before) &&
                    engine::core::log_register_sink(&count_error, &errors),
                "watch the log");
  g_tests.check(rename_cooked("prop", "away") && run_sweeps(pipeline) &&
                    half_extents(&after) && (after.x == before.x) &&
                    (errors == 0),
                "a mesh whose files are gone stays in use, without an error");
  g_tests.check(rename_cooked("away", "prop") && run_sweeps(pipeline) &&
                    half_extents(&after) && (after.x == before.x) &&
                    (errors == 0),
                "nor is it an error when they are back");
  engine::core::log_unregister_sink(&count_error, &errors);
}

/// EXPECTATION: a cook that lands right after the mesh was loaded is shown.
/// On base the poll, a quarter of a second apart, took whatever cook it
/// first found for the one in use, and the mesh stayed as it was.
void check_recooked_at_once(engine::EnginePipeline &pipeline,
                            const engine::math::Vec3 &first) {
  g_tests.check(author_scale(4.0F) && cook() && bump("prop.mesh.cookstamp"),
                "recook the mesh at scale 4 right after its load");
  engine::math::Vec3 shown{};
  g_tests.check(run_until(pipeline,
                          [&]() {
                            return half_extents(&shown) &&
                                   (shown.x == 4.0F * first.x);
                          }),
                "a cook that lands right after the load is shown");
}

void run_checks(engine::EnginePipeline &pipeline) {
  g_tests.check(engine::runtime::editor_request_mesh_asset(kMeshPath) != 0U,
                "the cooked mesh is requested");
  engine::math::Vec3 first{};
  g_tests.check(run_until(pipeline, [&first]() { return half_extents(&first); }),
                "the cooked mesh loads");
  check_recooked_at_once(pipeline, first);
  g_tests.check(run_sweeps(pipeline), "the poll sweeps the loaded mesh");

  // Acceptance: a recook reaches the loaded mesh without a restart.
  g_tests.check(author_scale(2.0F) && cook() && bump("prop.mesh.cookstamp"),
                "recook the mesh at scale 2");
  engine::math::Vec3 scaled{};
  const bool reloaded = run_until(pipeline, [&]() {
    return half_extents(&scaled) && (scaled.x == 2.0F * first.x);
  });
  g_tests.check(reloaded, "the recooked mesh replaces the loaded one");
  g_tests.check((scaled.y == 2.0F * first.y) && (scaled.z == 2.0F * first.z),
                "every extent doubles, exactly");

  check_moved_away(pipeline);

  // A cooked mesh its stamp does not certify keeps the previous one.
  {
    std::ofstream torn(project_file("prop.mesh"),
                       std::ios::binary | std::ios::trunc);
    torn << "not a mesh";
  }
  g_tests.check(bump("prop.mesh.cookstamp"), "touch the stamp");
  g_tests.check(run_sweeps(pipeline), "the poll sweeps after the torn cook");
  engine::math::Vec3 kept{};
  g_tests.check(half_extents(&kept) && (kept.x == scaled.x) &&
                    (kept.y == scaled.y) && (kept.z == scaled.z),
                "a cook that does not load leaves the previous mesh serving");
}

} // namespace

int main() {
  if (!engine::tests::write_prop_project(kProject, ENGINE_TEST_SOURCE_GLTF) ||
      (engine::tests::run_tool({ENGINE_TEST_ASSET_PACKER, "--init-meta",
                                kProject}) != 0) ||
      !cook()) {
    g_tests.fail("write and cook the project");
    return g_tests.finish("pipeline mesh hot reload tests");
  }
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
  config.editorScenePath = "pipeline_mesh_hot_reload_missing.scene";
  if (!engine::bootstrap(config)) {
    g_tests.fail("bootstrap");
  } else {
    {
      engine::EnginePipeline pipeline;
      if (!pipeline.initialize(0U)) {
        g_tests.fail("initialize the pipeline");
      } else {
        run_checks(pipeline);
      }
      pipeline.teardown();
    }
    engine::shutdown();
  }
  engine::runtime::set_editor_bridge(nullptr);

  std::error_code ec{};
  fs::remove_all(kProject, ec);
  return g_tests.finish("pipeline mesh hot reload tests");
}
