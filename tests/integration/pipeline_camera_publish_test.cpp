// Regression for #1234: a Camera added during play is what the next frame
// presents, whether or not that frame runs a fixed step. The camera
// advances once per step, and a frame with no step evaluated nothing, so a
// Camera added between steps was not published until one came; with the
// frame rate uncapped, the GPU suite's six frames after adding one could
// all fall inside a single step and present the cleared back buffer.
// The presented pose is the camera's own, not one blended from the view
// before it: one side of a Camera appearing presents no camera, so there
// is nothing to carry across it. Drives the production EnginePipeline
// headless with injected frame deltas, so nothing depends on timing.

#include "../asset_root.h"
#include "../cvar_int.h"
#include "engine/core/cvar.h"
#include "engine/core/engine_stats.h"
#include "engine/core/simulation_clock.h"
#include "engine/engine.h"
#include "engine/math/transform.h"
#include "engine/renderer/camera.h"
#include "engine/runtime/editor_bridge.h"
#include "engine/runtime/engine_pipeline.h"
#include "engine/runtime/scene_serializer.h"
#include "engine/runtime/world.h"

#include <cstdio>

namespace {

using engine::runtime::Entity;
using engine::runtime::kInvalidEntity;
using engine::runtime::World;

World *g_world = nullptr;
engine::math::Vec3 g_presented{};
bool g_presentedSeen = false;

void capture_world(World *world) noexcept { g_world = world; }
bool always_playing() noexcept { return true; }
bool never_paused() noexcept { return false; }

/// The bridge's render callback runs between the flush and the present,
/// the moment the active camera is the view the frame was drawn with.
void observe_presented_camera(float, float) noexcept {
  g_presented = engine::renderer::get_active_camera().position;
  g_presentedSeen = true;
}

/// Runs one frame `steps` fixed steps long; false when it did not run.
bool run_frame(engine::EnginePipeline &pipeline, double steps) noexcept {
  g_presentedSeen = false;
  return pipeline.set_frame_delta_override(engine::core::kFixedDeltaSeconds *
                                           steps) &&
         pipeline.execute_frame();
}

/// Adds an active Camera at `position` looking at the origin.
Entity add_camera(World &world, const engine::math::Vec3 &position) noexcept {
  engine::runtime::Transform transform{};
  transform.position = position;
  if (!engine::math::look_rotation(engine::math::mul(position, -1.0F),
                                   engine::math::Vec3(0.0F, 1.0F, 0.0F),
                                   &transform.rotation)) {
    return kInvalidEntity;
  }
  const Entity owner = world.create_scene_object(transform);
  engine::runtime::CameraComponent camera{};
  camera.blendSpeed = 1000.0F;
  camera.priority = 10.0F;
  return ((owner != kInvalidEntity) && world.add_camera_component(owner, camera))
             ? owner
             : kInvalidEntity;
}

int check(engine::EnginePipeline &pipeline) noexcept {
  engine::runtime::reset_world(*g_world);
  // Frames of a whole step each settle the camera samples on a scene with
  // no Camera: what play looks like before one is added.
  for (int frame = 0; frame < 4; ++frame) {
    if (!run_frame(pipeline, 1.0)) {
      std::fprintf(stderr, "FAIL: a settling frame did not run\n");
      return 10;
    }
  }
  const engine::math::Vec3 pose(7.0F, 3.0F, 9.0F);
  if (add_camera(*g_world, pose) == kInvalidEntity) {
    std::fprintf(stderr, "FAIL: the Camera could not be added\n");
    return 11;
  }
  // A quarter of a step: the clock runs no step this frame.
  if (!run_frame(pipeline, 0.25) || !g_presentedSeen) {
    std::fprintf(stderr, "FAIL: the frame after adding the Camera did not "
                         "present\n");
    return 12;
  }
  if (engine::core::get_engine_stats().fixedSteps != 0U) {
    std::fprintf(stderr, "FAIL: the frame ran a step, so it tests nothing\n");
    return 13;
  }
  // EXPECTATION: the frame presents the new Camera's own position. Both
  // samples are that pose, so the frame's blend between them returns it
  // exactly.
  if ((g_presented.x != pose.x) || (g_presented.y != pose.y) ||
      (g_presented.z != pose.z)) {
    std::fprintf(stderr,
                 "FAIL: the frame after adding a Camera presented "
                 "(%.3f, %.3f, %.3f), not the Camera at (7, 3, 9)\n",
                 static_cast<double>(g_presented.x),
                 static_cast<double>(g_presented.y),
                 static_cast<double>(g_presented.z));
    return 14;
  }
  return 0;
}

} // namespace

/// Runs this executable or test program.
int main() {
  if (!engine::tests::enter_asset_root()) {
    std::fprintf(stderr, "FAIL: assets\n");
    return 1;
  }
  engine::runtime::EditorBridge bridge{};
  bridge.set_world = &capture_world;
  bridge.is_playing = &always_playing;
  bridge.is_paused = &never_paused;
  bridge.render = &observe_presented_camera;
  engine::runtime::set_editor_bridge(&bridge);

  engine::EngineConfig config{};
  config.core.platform.headless = true;
  if (!engine::bootstrap(config)) {
    std::fprintf(stderr, "FAIL: bootstrap\n");
    return 2;
  }
  int result = 0;
  {
    engine::EnginePipeline pipeline;
    if (!pipeline.initialize(0U) || (g_world == nullptr)) {
      std::fprintf(stderr, "FAIL: pipeline initialize\n");
      result = 3;
    } else {
      static_cast<void>(engine::tests::set_cvar_int("r_max_fps", 0));
      result = check(pipeline);
      pipeline.clear_frame_delta_override();
    }
    pipeline.teardown();
  }
  engine::runtime::set_editor_bridge(nullptr);
  engine::shutdown();
  if (result == 0) {
    std::printf("pipeline_camera_publish_test: all tests passed\n");
  }
  return result;
}
