// Benchmarks the CPU's per-frame cost of a still Mesh Scatter drawn as a
// GPU instance set (#1260): the frame's SceneInstanceSets collect and the
// production render prep, run on a scatter of 10,000 instances and on
// one of 1,000,000, each in view and casting into the sun's shadow. The
// set's instances are written once, on the first frame, and render prep
// leaves the camera draws to the set and keeps at most
// kMeshScatterCpuInstances shadow casters, so a still frame costs the same
// at either count. The gate metric is the ratio of the larger's median
// frame to the smaller's, which holds on any runner; the absolute
// milliseconds are reported as diagnostics. The renderer's own share, the
// culling dispatches and indirect draws, makes the same device calls at
// any count (engine_integration_instance_cull_gpu).

#include "../render_prep_harness.h"
#include "scene_instance_sets.h"

#include "engine/core/job_system.h"
#include "engine/renderer/asset_database.h"
#include "engine/renderer/command_buffer.h"
#include "engine/renderer/mesh_loader.h"
#include "engine/runtime/render_prep_pipeline.h"
#include "engine/runtime/world.h"

#include <algorithm>
#include <chrono>
#include <cstdint>
#include <cstdio>
#include <cstring>
#include <memory>
#include <new>

namespace {

namespace renderer = engine::renderer;
namespace rt = engine::runtime;
using engine::math::Vec3;
using Clock = std::chrono::high_resolution_clock;

constexpr std::uint32_t kFewInstances = 10000U;
constexpr std::uint32_t kManyInstances = 1000000U;
/// Frames run before sampling: the first writes the set's instances.
constexpr std::size_t kWarmupFrames = 3U;
constexpr std::size_t kSampleFrames = 31U;

/// Everything a frame runs on.
struct Scene final {
  std::unique_ptr<rt::World> world{new (std::nothrow) rt::World()};
  std::unique_ptr<renderer::AssetDatabase> database{
      new (std::nothrow) renderer::AssetDatabase()};
  std::unique_ptr<renderer::GpuMeshRegistry> registry{
      new (std::nothrow) renderer::GpuMeshRegistry()};
  std::unique_ptr<renderer::CommandBufferBuilder> main{
      new (std::nothrow) renderer::CommandBufferBuilder()};
  std::unique_ptr<renderer::CommandBufferBuilder> auxiliary{
      new (std::nothrow) renderer::CommandBufferBuilder()};
  std::unique_ptr<rt::RenderPrepPipelineContext> context{
      new (std::nothrow) rt::RenderPrepPipelineContext()};
  std::unique_ptr<rt::SceneInstanceSets> sets{new (std::nothrow)
                                                  rt::SceneInstanceSets()};

  bool ready() const noexcept {
    return (world != nullptr) && (database != nullptr) &&
           (registry != nullptr) && (main != nullptr) &&
           (auxiliary != nullptr) && (context != nullptr) && (sets != nullptr);
  }
};

engine::content::AssetId register_mesh(Scene &scene) noexcept {
  renderer::clear_asset_database(scene.database.get());
  renderer::GpuMesh mesh{};
  mesh.vertexCount = 3U;
  mesh.boundsHalfExtents = Vec3(0.05F, 0.05F, 0.05F);
  const renderer::MeshHandle handle =
      renderer::register_gpu_mesh(scene.registry.get(), mesh);
  const char *path = "bench://scatter-unit.mesh";
  const engine::content::AssetId id =
      engine::content::make_asset_id_from_path(path);
  if ((handle == renderer::kInvalidMeshHandle) ||
      !renderer::register_mesh_asset(scene.database.get(), id, path, handle)) {
    return engine::content::kInvalidAssetId;
  }
  return id;
}

/// A scatter of `count` instances in front of the camera, casting.
bool build_scene(Scene &scene, std::uint32_t count) noexcept {
  rt::MeshScatterComponent scatter{};
  scatter.meshAssetId = register_mesh(scene);
  scatter.count = count;
  scatter.size = Vec3(8.0F, 0.0F, 8.0F);
  const rt::Entity entity = scene.world->create_scene_object();
  return (scatter.meshAssetId != engine::content::kInvalidAssetId) &&
         (entity != rt::kInvalidEntity) &&
         scene.world->add_mesh_scatter(entity, scatter);
}

/// One frame: the sets collected, then render prep given them, as the
/// pipeline runs them; its cost in milliseconds, or a negative value when
/// it did not run or the scatter was not one whole set.
double run_frame(Scene &scene, std::uint32_t count) noexcept {
  renderer::CameraState camera{};
  camera.position = Vec3(0.0F, 6.0F, 10.0F);
  camera.target = Vec3(0.0F, 0.0F, 0.0F);
  rt::RenderPrepAuxiliaryInputs inputs{};
  inputs.directionalShadow = true;
  inputs.lightDirection = Vec3(0.2F, -1.0F, 0.1F);
  inputs.sweepDistance = 100.0F;
  inputs.instanceSets = scene.sets.get();
  // wall-clock: diagnostic
  const auto start = Clock::now();
  scene.sets->collect(*scene.world, scene.database.get(), 1.0F, true);
  const bool prepared = engine::tests::run_render_prep(
      scene.world.get(), scene.context.get(), scene.main.get(),
      scene.database.get(), scene.registry.get(),
      rt::make_render_prep_view(camera, 1.0F), 256U, scene.auxiliary.get(),
      &inputs);
  // wall-clock: diagnostic
  const auto end = Clock::now();
  const renderer::InstanceSetList &list = scene.sets->draw_list();
  if (!prepared || (list.count != 1U) || (list.sets[0].count != count)) {
    return -1.0;
  }
  return std::chrono::duration<double, std::milli>(end - start).count();
}

/// The median frame of a scatter of `count` instances; negative on
/// failure.
double median_frame_ms(std::uint32_t count) noexcept {
  Scene scene{};
  if (!scene.ready() || !build_scene(scene, count)) {
    return -1.0;
  }
  double samples[kSampleFrames] = {};
  for (std::size_t frame = 0U; frame < (kWarmupFrames + kSampleFrames);
       ++frame) {
    const double ms = run_frame(scene, count);
    if (ms < 0.0) {
      return -1.0;
    }
    if (frame >= kWarmupFrames) {
      samples[frame - kWarmupFrames] = ms;
    }
  }
  std::sort(samples, samples + kSampleFrames);
  return samples[kSampleFrames / 2U];
}

const char *json_out(int argc, char **argv) noexcept {
  for (int i = 1; (i + 1) < argc; ++i) {
    if (std::strcmp(argv[i], "--json-out") == 0) {
      return argv[i + 1];
    }
  }
  return nullptr;
}

bool write_json(const char *path, double fewMs, double manyMs,
                double ratio) noexcept {
  if (path == nullptr) {
    return true;
  }
  FILE *file = nullptr;
#if defined(_MSC_VER)
  if (fopen_s(&file, path, "wb") != 0) {
    return false;
  }
#else
  file = std::fopen(path, "wb");
#endif
  if (file == nullptr) {
    return false;
  }
  const int wrote = std::fprintf(file,
                                 "{\n  \"scatter_frame_few_ms\": %.6f,\n"
                                 "  \"scatter_frame_many_ms\": %.6f,\n"
                                 "  \"scatter_frame_ratio\": %.6f\n}\n",
                                 fewMs, manyMs, ratio);
  return (std::fclose(file) == 0) && (wrote > 0);
}

} // namespace

/// Runs the benchmark; --json-out writes its metrics.
int main(int argc, char **argv) {
  if (!engine::core::initialize_job_system(0U)) {
    std::printf("FAIL: job system\n");
    return 1;
  }
  const double fewMs = median_frame_ms(kFewInstances);
  const double manyMs = median_frame_ms(kManyInstances);
  engine::core::shutdown_job_system();
  if ((fewMs <= 0.0) || (manyMs <= 0.0)) {
    std::printf("FAIL: a frame did not run, or the scatter was not one "
                "whole set\n");
    return 2;
  }
  const double ratio = manyMs / fewMs;
  std::printf("[scatter_frame] %u instances %.4f ms, %u instances %.4f ms, "
              "ratio %.3f\n",
              kFewInstances, fewMs, kManyInstances, manyMs, ratio);
  if (!write_json(json_out(argc, argv), fewMs, manyMs, ratio)) {
    std::printf("FAIL: writing json output\n");
    return 3;
  }
  return 0;
}
