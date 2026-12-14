// Counts the pipeline keys (pipeline_key.h) the engine's frames draw with,
// on the forward and the deferred path. A backend that builds pipeline
// objects ahead of time needs one for each distinct key, so the count is
// what such a backend would build for the frame. It depends on what the
// scene is drawn with, not how much of it there is: a grid of cubes under
// a shadowed sun draws with the same keys at one size and at twice that,
// and a settled scene draws with the same keys frame after frame. Each
// count is printed, so a change that moves it shows by how much.
//
// A device that counts no pipelines is a stated skip.

#include "../gpu_scene_fixture.h"

#include "engine/renderer/command_buffer.h"
#include "engine/renderer/render_device.h"

#include <cstdint>
#include <cstdio>

namespace {

using engine::runtime::Entity;
using engine::runtime::kInvalidEntity;
using engine::runtime::World;

/// Cubes along each side of one grid.
constexpr int kGridSide = 4;

/// The pipeline keys and draws of the last frame the device finished.
struct FramePipelines final {
  std::uint32_t pipelines = 0U;
  std::uint32_t draws = 0U;
};

FramePipelines last_frame() noexcept {
  const engine::renderer::RendererFrameStats stats =
      engine::renderer::renderer_get_last_frame_stats();
  return FramePipelines{stats.devicePipelines, stats.deviceDraws};
}

/// Adds a `kGridSide` x `kGridSide` grid of cubes at height `row`, each a
/// colour of its own, so none shares an instanced batch.
bool add_grid(World &world, float row) noexcept {
  for (int x = 0; x < kGridSide; ++x) {
    for (int z = 0; z < kGridSide; ++z) {
      engine::runtime::Transform transform{};
      transform.position =
          engine::math::Vec3(static_cast<float>(x) * 1.5F - 2.25F, row,
                             static_cast<float>(z) * 1.5F - 2.25F);
      transform.scale = engine::math::Vec3(0.5F, 0.5F, 0.5F);
      const engine::math::Vec3 albedo(0.2F + 0.05F * static_cast<float>(x),
                                      0.2F + 0.05F * static_cast<float>(z),
                                      0.3F + 0.1F * row);
      if (engine::tests::add_builtin_mesh(world, "builtin://cube", transform,
                                          albedo) == kInvalidEntity) {
        return false;
      }
    }
  }
  return true;
}

/// A sun, a camera and one grid on the path `r_deferred` names; false when
/// the World refuses any of it.
bool author_scene(engine::EnginePipeline &pipeline, World &world,
                  bool deferred) noexcept {
  engine::tests::checked(engine::core::cvar_set_bool("r_deferred", deferred),
                         "r_deferred");
  engine::runtime::reset_world(world);
  engine::runtime::LightComponent sun{};
  sun.direction = engine::math::Vec3(0.3F, -1.0F, 0.2F);
  const Entity light = world.create_scene_object();
  return (light != kInvalidEntity) && world.add_light_component(light, sun) &&
         engine::tests::look_from(world, engine::math::Vec3(0.0F, 6.0F, 9.0F),
                                  engine::math::Vec3(0.0F, 0.5F, 0.0F)) &&
         add_grid(world, 0.0F) && engine::tests::settle_frames(pipeline, 4);
}

/// Checks the path `r_deferred` names; 0 when its keys hold, else the
/// step that failed.
int check_path(engine::EnginePipeline &pipeline, World &world, bool deferred,
               const char *name) noexcept {
  if (!author_scene(pipeline, world, deferred)) {
    return 1;
  }
  const FramePipelines settled = last_frame();
  if (!engine::tests::settle_frames(pipeline, 1)) {
    return 2;
  }
  const FramePipelines next = last_frame();
  if (!add_grid(world, 1.25F) || !engine::tests::settle_frames(pipeline, 4)) {
    return 3;
  }
  const FramePipelines doubled = last_frame();
  std::printf("%s: %u pipelines over %u draws, then %u over %u, then %u "
              "over %u with a second grid\n",
              name, settled.pipelines, settled.draws, next.pipelines,
              next.draws, doubled.pipelines, doubled.draws);
  if ((settled.pipelines == 0U) || (next.pipelines != settled.pipelines)) {
    std::fprintf(stderr,
                 "FAIL: %s: a settled scene drew with %u pipelines, then "
                 "%u\n",
                 name, settled.pipelines, next.pipelines);
    return 4;
  }
  if ((doubled.draws <= settled.draws) ||
      (doubled.pipelines != settled.pipelines)) {
    std::fprintf(stderr,
                 "FAIL: %s: a second grid of the same cubes took %u "
                 "pipelines over %u draws, against %u over %u\n",
                 name, doubled.pipelines, doubled.draws, settled.pipelines,
                 settled.draws);
    return 5;
  }
  return 0;
}

int run(engine::EnginePipeline &pipeline, World &world) noexcept {
  if (!author_scene(pipeline, world, false)) {
    return 10;
  }
  if (last_frame().pipelines == 0U) {
    std::printf("SKIPPED: the render device counts no pipelines\n");
    return 0;
  }
  const int forward = check_path(pipeline, world, false, "forward");
  if (forward != 0) {
    return 10 + forward;
  }
  const int deferred = check_path(pipeline, world, true, "deferred");
  return (deferred != 0) ? (20 + deferred) : 0;
}

} // namespace

int main() {
  return engine::tests::run_gpu_scene_test("frame_pipelines_gpu_test", &run);
}
