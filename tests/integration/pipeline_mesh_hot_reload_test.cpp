// Verifies mesh hot reload through the production pipeline (#953's mesh
// part, the reload #150's Reimport relies on): a glTF cooked by the real
// asset packer loads; recooking it with a new scale factor reaches the
// loaded mesh without a restart, its bounds exactly doubled; and a cooked
// mesh replaced by bytes its stamp does not certify keeps the previous
// mesh serving. Headless, on the null render device, with an editor
// bridge published so the hot-reload stage polls. The poll runs on a
// wall-clock interval, so each wait is a bounded harness timeout; no
// elapsed time is asserted.

#include <chrono>
#include <cstdio>
#include <filesystem>
#include <fstream>
#include <string>
#include <system_error>
#include <thread>

#include "engine/content/asset_sidecar.h"
#include "engine/core/engine_stats.h"
#include "engine/engine.h"
#include "engine/runtime/editor_asset_service.h"
#include "engine/runtime/editor_bridge.h"
#include "engine/runtime/engine_pipeline.h"

#include "../asset_root.h"
#include "../test_harness.h"
#include "../tool_run.h"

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
  return fs::path(kProject) / "props" / name;
}

/// Copies the source glTF and its buffer into the project as prop.gltf.
bool write_project() {
  std::error_code ec{};
  fs::remove_all(kProject, ec);
  fs::create_directories(fs::path(kProject) / "props", ec);
  const fs::path source(ENGINE_TEST_SOURCE_GLTF);
  fs::path buffer = source;
  buffer.replace_extension(".bin");
  std::ifstream in(source, std::ios::binary);
  std::string text((std::istreambuf_iterator<char>(in)),
                   std::istreambuf_iterator<char>());
  const std::string oldBin = buffer.filename().string();
  for (std::size_t at = text.find(oldBin); at != std::string::npos;
       at = text.find(oldBin, at)) {
    text.replace(at, oldBin.size(), "prop.bin");
  }
  std::ofstream out(project_file("prop.gltf"), std::ios::binary);
  out << text;
  out.close();
  fs::copy_file(buffer, project_file("prop.bin"),
                fs::copy_options::overwrite_existing, ec);
  return !ec && out.good();
}

/// Cooks prop.gltf into prop.mesh with the production packer.
bool cook() {
  const std::string source = project_file("prop.gltf").string();
  const std::string output = project_file("prop.mesh").string();
  return engine::tests::run_tool(
             {ENGINE_TEST_ASSET_PACKER, source, output}) == 0;
}

/// Gives the source an identity and the mesh scale factor `scale`.
bool author_scale(float scale) {
  const std::string source = project_file("prop.gltf").string();
  engine::content::AssetSidecar sidecar{};
  if (engine::content::read_asset_sidecar(source.c_str(), &sidecar) !=
      engine::content::SidecarReadResult::Ok) {
    return false;
  }
  sidecar.hasMeshImport = true;
  sidecar.meshImport.scaleFactor = scale;
  return engine::content::write_asset_sidecar(source.c_str(), sidecar);
}

/// Moves `name`'s write time a whole second on, so the change is visible
/// however coarse the filesystem's clock.
bool bump(const char *name) {
  std::error_code ec{};
  const fs::path path = project_file(name);
  const auto before = fs::last_write_time(path, ec);
  fs::last_write_time(path, before + std::chrono::seconds(1), ec);
  return !ec;
}

bool bridge_is_playing() noexcept { return false; }
bool bridge_is_paused() noexcept { return false; }

/// Runs frames until `done` holds after a frame, or the harness timeout.
template <typename Done>
bool run_until(engine::EnginePipeline &pipeline, Done done) {
  // wall-clock: harness-timeout
  const auto deadline =
      std::chrono::steady_clock::now() + std::chrono::seconds(20);
  // wall-clock: harness-timeout
  while (std::chrono::steady_clock::now() < deadline) {
    if (!pipeline.execute_frame()) {
      return false;
    }
    if (done()) {
      return true;
    }
    std::this_thread::sleep_for(std::chrono::milliseconds(10));
  }
  return false;
}

/// Runs frames until the hot-reload stage has polled several times since
/// the call, each poll sweeping every mesh this project loads.
bool run_sweeps(engine::EnginePipeline &pipeline) {
  std::uint32_t polls = 0U;
  return run_until(pipeline, [&polls]() {
    polls += engine::core::get_engine_stats().hotReloadPolls;
    return polls > 4U;
  });
}

/// The loaded mesh's half extents; false when it is not loaded.
bool half_extents(engine::math::Vec3 *out) {
  engine::math::Vec3 center{};
  return engine::runtime::editor_mesh_local_bounds(
      engine::content::make_asset_id_from_path(kMeshPath), &center, out);
}

void run_checks(engine::EnginePipeline &pipeline) {
  g_tests.check(engine::runtime::editor_request_mesh_asset(kMeshPath) != 0U,
                "the cooked mesh is requested");
  engine::math::Vec3 first{};
  g_tests.check(run_until(pipeline, [&first]() { return half_extents(&first); }),
                "the cooked mesh loads");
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
  if (!write_project() ||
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
