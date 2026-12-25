// What the Game view shows between two cameras, through the production
// EnginePipeline headless at four frames a step (#1703). Frames between two
// steps are drawn between the views of those steps; across a cut that put
// them on the way from the one camera to the other, where no camera stood,
// for as long as a step lasts. Now a hand-over that takes no time, by a
// Blend Speed of 0 or one so high that it is over within the step, shows
// the first camera, then the second and nothing else, and goes on smoothly
// on the second as that moves; one that takes time still passes between
// them. Every frame's delta is injected, so nothing depends on timing.

#include "../asset_root.h"
#include "../cvar_int.h"
#include "../test_harness.h"
#include "engine/core/simulation_clock.h"
#include "engine/engine.h"
#include "engine/renderer/camera.h"
#include "engine/runtime/editor_bridge.h"
#include "engine/runtime/engine_pipeline.h"
#include "engine/runtime/physics_bridge.h"
#include "engine/runtime/scene_serializer.h"
#include "engine/runtime/world.h"

#include <cstddef>
#include <cstdio>
#include <vector>

namespace {

namespace rt = engine::runtime;

using engine::math::Vec3;
using engine::renderer::CameraState;

engine::tests::TestContext g_tests;

rt::World *g_world = nullptr;
/// The camera the frame drawn last was drawn with.
CameraState g_drawn{};

void capture_world(rt::World *world) noexcept { g_world = world; }
bool always_playing() noexcept { return true; }
bool never_paused() noexcept { return false; }
/// Called once a frame's views are drawn and before the camera between the
/// steps is put back.
void note_camera(float, float) noexcept {
  g_drawn = engine::renderer::get_active_camera();
}

constexpr int kFramesPerStep = 4;
const Vec3 kFirstPlace(-8.0F, 1.0F, 4.0F);
const Vec3 kSecondPlace(16.0F, 3.0F, 2.0F);
/// The second camera rides a body that crosses the view at this speed, so
/// its height tells which camera a frame shows and its place how far it is.
constexpr float kSecondSpeed = 12.0F;

/// Runs `count` frames of a quarter step and gives the camera each was drawn
/// with; short when one failed.
std::vector<CameraState> run_frames(engine::EnginePipeline &pipeline,
                                    int count) {
  std::vector<CameraState> drawn;
  drawn.reserve(static_cast<std::size_t>(count));
  const double delta = engine::core::kFixedDeltaSeconds / kFramesPerStep;
  for (int i = 0; i < count; ++i) {
    if (!pipeline.set_frame_delta_override(delta) ||
        !pipeline.execute_frame()) {
      break;
    }
    drawn.push_back(g_drawn);
  }
  return drawn;
}

rt::Entity add_camera(const Vec3 &place, float priority,
                      float blendSpeed) noexcept {
  rt::Transform transform{};
  transform.position = place;
  const rt::Entity entity = g_world->create_scene_object(transform);
  rt::CameraComponent camera{};
  camera.priority = priority;
  camera.blendSpeed = blendSpeed;
  return ((entity != rt::kInvalidEntity) &&
          g_world->add_camera_component(entity, camera))
             ? entity
             : rt::kInvalidEntity;
}

/// Shows the first camera until it has settled, prefers a second one with
/// `blendSpeed` and gives the camera each of the next `frames` was drawn
/// with; empty when the scene could not be made.
std::vector<CameraState> hand_over(engine::EnginePipeline &pipeline,
                                   float blendSpeed, int frames) {
  rt::reset_world(*g_world);
  rt::set_gravity(*g_world, 0.0F, 0.0F, 0.0F);
  const rt::Entity first = add_camera(kFirstPlace, 1.0F, blendSpeed);
  const rt::Entity second = add_camera(kSecondPlace, 0.0F, blendSpeed);
  rt::RigidBody body{};
  body.velocity = Vec3(kSecondSpeed, 0.0F, 0.0F);
  if ((first == rt::kInvalidEntity) || (second == rt::kInvalidEntity) ||
      !g_world->add_rigid_body(second, body)) {
    return {};
  }
  const std::vector<CameraState> before =
      run_frames(pipeline, 4 * kFramesPerStep);
  rt::CameraComponent camera{};
  if (before.empty() || (before.back().position.y != kFirstPlace.y) ||
      !g_world->get_camera_component(second, &camera)) {
    return {};
  }
  camera.priority = 2.0F;
  if (!g_world->add_camera_component(second, camera)) {
    return {};
  }
  return run_frames(pipeline, frames);
}

/// EXPECTATION: every frame shows the first camera or the second, the
/// second once it has been shown, and the second's own way from step to
/// step is drawn frame by frame.
void check_cut(engine::EnginePipeline &pipeline, float blendSpeed) {
  constexpr int kFrames = 6 * kFramesPerStep;
  const std::vector<CameraState> drawn =
      hand_over(pipeline, blendSpeed, kFrames);
  g_tests.check(drawn.size() == static_cast<std::size_t>(kFrames),
                "the frames of a cut are drawn");
  int onFirst = 0;
  int onSecond = 0;
  int elsewhere = 0;
  bool wentBack = false;
  for (const CameraState &camera : drawn) {
    if (camera.position.y == kSecondPlace.y) {
      ++onSecond;
    } else if (camera.position.y == kFirstPlace.y) {
      ++onFirst;
      wentBack = wentBack || (onSecond > 0);
    } else {
      ++elsewhere;
    }
  }
  if (elsewhere > 0) {
    std::fprintf(stderr, "blend speed %g: %d frames between the cameras\n",
                 static_cast<double>(blendSpeed), elsewhere);
  }
  g_tests.check(elsewhere == 0, "no frame stands between the two cameras");
  g_tests.check((onSecond >= (kFrames - kFramesPerStep)) && !wentBack &&
                    ((onFirst + onSecond) == kFrames),
                "the second is shown from the next step on");
  // Past the step of the cut the camera is drawn between its own places.
  bool moves = drawn.size() == static_cast<std::size_t>(kFrames);
  for (std::size_t i = drawn.size() / 2U; i < drawn.size(); ++i) {
    moves = moves && (drawn[i].position.x > drawn[i - 1U].position.x);
  }
  g_tests.check(moves, "and moves on with every frame, not every step");
}

/// EXPECTATION: a hand-over that takes time is seen on its way.
void check_blend(engine::EnginePipeline &pipeline) {
  // Half a second from one camera to the other: thirty steps.
  const std::vector<CameraState> drawn =
      hand_over(pipeline, 2.0F, 6 * kFramesPerStep);
  int between = 0;
  for (const CameraState &camera : drawn) {
    between += ((camera.position.y > kFirstPlace.y) &&
                (camera.position.y < kSecondPlace.y))
                   ? 1
                   : 0;
  }
  g_tests.check(between >= (5 * kFramesPerStep),
                "a hand-over of half a second passes between them");
}

/// Runs the checks on one pipeline; what a failed start says.
const char *run() {
  engine::EnginePipeline pipeline;
  const char *problem = nullptr;
  if (!pipeline.initialize(0U) || (g_world == nullptr)) {
    problem = "the pipeline starts";
  } else {
    static_cast<void>(engine::tests::set_cvar_int("r_max_fps", 0));
    check_cut(pipeline, 0.0F);
    check_cut(pipeline, 1000.0F);
    check_blend(pipeline);
    pipeline.clear_frame_delta_override();
  }
  pipeline.teardown();
  return problem;
}

} // namespace

int main() {
  if (!engine::tests::enter_asset_root()) {
    std::fprintf(stderr, "FAIL: the sample project is not beside the test\n");
    return 1;
  }
  rt::EditorBridge bridge{};
  bridge.set_world = &capture_world;
  bridge.is_playing = &always_playing;
  bridge.is_paused = &never_paused;
  bridge.render = &note_camera;
  rt::set_editor_bridge(&bridge);

  engine::EngineConfig config{};
  config.core.platform.headless = true;
  if (!engine::bootstrap(config)) {
    rt::set_editor_bridge(nullptr);
    std::fprintf(stderr, "FAIL: the engine starts\n");
    return 2;
  }
  const char *problem = run();
  if (problem != nullptr) {
    g_tests.fail(problem);
  }
  engine::shutdown();
  rt::set_editor_bridge(nullptr);
  return g_tests.finish("pipeline_camera_cut");
}
