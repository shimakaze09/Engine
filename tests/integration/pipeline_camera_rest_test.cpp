// The Game view while nothing moves, through the production EnginePipeline
// headless (#1699). In an editor that is not playing it shows, on the next
// frame, what an edit made of the scene's cameras: another camera preferred
// or switched off, another arm length, a wall put in the arm's way or taken
// down again; and Play starts from that very view. In a paused game a
// hand-over between two cameras stands still however many frames are drawn,
// then goes on. Before, a stopped editor stayed on the camera it had first
// shown, an arm never got its new length and stayed as short as a wall had
// once made it, and the paused hand-over crept on with every frame. Every
// frame's delta is injected, so nothing depends on timing.

#include "../asset_root.h"
#include "../cvar_int.h"
#include "../test_harness.h"
#include "engine/core/engine_stats.h"
#include "engine/core/simulation_clock.h"
#include "engine/engine.h"
#include "engine/renderer/camera.h"
#include "engine/runtime/editor_bridge.h"
#include "engine/runtime/engine_pipeline.h"
#include "engine/runtime/physics_bridge.h"
#include "engine/runtime/scene_serializer.h"
#include "engine/runtime/world.h"

#include <cmath>
#include <cstddef>
#include <cstdio>
#include <memory>

namespace {

namespace rt = engine::runtime;

using engine::math::Vec3;

engine::tests::TestContext g_tests;

rt::World *g_world = nullptr;
bool g_playing = false;
bool g_paused = false;

void capture_world(rt::World *world) noexcept { g_world = world; }
bool is_playing() noexcept { return g_playing; }
bool is_paused() noexcept { return g_paused; }
/// An editor whose Game tab lies over its Scene view.
bool no_scene_view(engine::renderer::RenderViewDesc *) noexcept {
  return false;
}

/// Runs one frame a fixed step long and gives the camera the Game view is
/// drawn with after it; no camera anywhere near the scene when it failed.
engine::renderer::CameraState
next_view(engine::EnginePipeline &pipeline) noexcept {
  if (!pipeline.set_frame_delta_override(engine::core::kFixedDeltaSeconds) ||
      !pipeline.execute_frame()) {
    engine::renderer::CameraState none{};
    none.position = Vec3(-1.0e6F, -1.0e6F, -1.0e6F);
    return none;
  }
  return engine::renderer::get_active_camera();
}

bool same(const Vec3 &a, const Vec3 &b) noexcept {
  return (a.x == b.x) && (a.y == b.y) && (a.z == b.z);
}

/// Writes one component as the Inspector does: read whole, changed, written
/// whole. False when the entity has none.
template <typename Change>
bool edit_camera(rt::Entity entity, Change change) noexcept {
  rt::CameraComponent camera{};
  if (!g_world->get_camera_component(entity, &camera)) {
    return false;
  }
  change(camera);
  return g_world->add_camera_component(entity, camera);
}

bool set_arm_length(rt::Entity entity, float length) noexcept {
  rt::SpringArmComponent arm{};
  if (!g_world->get_spring_arm(entity, &arm)) {
    return false;
  }
  arm.armLength = length;
  return g_world->add_spring_arm(entity, arm);
}

constexpr float kFirstFov = 0.75F;
constexpr float kSecondFov = 1.25F;
const Vec3 kFirstPlace(-8.0F, 1.0F, 4.0F);
const Vec3 kSecondPlace(16.0F, 3.0F, 2.0F);

rt::Entity add_camera(const Vec3 &place, float priority,
                      float fovRadians) noexcept {
  rt::Transform transform{};
  transform.position = place;
  const rt::Entity entity = g_world->create_scene_object(transform);
  rt::CameraComponent camera{};
  camera.priority = priority;
  camera.fovRadians = fovRadians;
  // Half a second from one camera to the next: thirty steps.
  camera.blendSpeed = 2.0F;
  return ((entity != rt::kInvalidEntity) &&
          g_world->add_camera_component(entity, camera))
             ? entity
             : rt::kInvalidEntity;
}

/// EXPECTATION: a stopped editor's Game view is the preferred camera's on
/// the frame after an edit made it so.
void check_switch_at_rest(engine::EnginePipeline &pipeline) noexcept {
  rt::reset_world(*g_world);
  const rt::Entity first = add_camera(kFirstPlace, 1.0F, kFirstFov);
  const rt::Entity second = add_camera(kSecondPlace, 0.0F, kSecondFov);
  g_tests.check((first != rt::kInvalidEntity) && (second != rt::kInvalidEntity),
                "a scene with two cameras");
  const auto shows = [&pipeline](const Vec3 &place, float fov) noexcept {
    const engine::renderer::CameraState view = next_view(pipeline);
    return same(view.position, place) && (view.fovRadians == fov);
  };
  g_tests.check(shows(kFirstPlace, kFirstFov), "stopped, the first is shown");
  g_tests.check(edit_camera(second,
                            [](rt::CameraComponent &camera) noexcept {
                              camera.priority = 2.0F;
                            }) &&
                    shows(kSecondPlace, kSecondFov),
                "the second is shown once it is preferred");
  g_tests.check(edit_camera(second,
                            [](rt::CameraComponent &camera) noexcept {
                              camera.active = false;
                            }) &&
                    shows(kFirstPlace, kFirstFov),
                "the first again once the second is switched off");
  g_tests.check(edit_camera(second,
                            [](rt::CameraComponent &camera) noexcept {
                              camera.active = true;
                            }) &&
                    shows(kSecondPlace, kSecondFov),
                "and the second once it is switched on");
  g_tests.check(g_world->remove_camera_component(second) &&
                    shows(kFirstPlace, kFirstFov),
                "the first again once the second is gone");
}

constexpr float kArmLength = 5.0F;
constexpr float kLongArm = 10.0F;
/// A box this far behind the pivot, 1 m thick, meets a camera 0.25 m round
/// 0.75 m before its middle.
constexpr float kWallPlace = 4.0F;
constexpr float kWallDistance = 3.25F;

/// The scene of a Camera on a spring arm about the World's origin, trailing
/// along +z.
rt::Entity add_rig() noexcept {
  const rt::Entity rig = add_camera(Vec3(), 1.0F, kFirstFov);
  rt::SpringArmComponent arm{};
  arm.armLength = kArmLength;
  arm.offset = Vec3();
  return ((rig != rt::kInvalidEntity) && g_world->add_spring_arm(rig, arm))
             ? rig
             : rt::kInvalidEntity;
}

rt::Entity add_wall() noexcept {
  rt::Transform place{};
  place.position = Vec3(0.0F, 0.0F, kWallPlace);
  const rt::Entity wall = g_world->create_scene_object(place);
  rt::Collider box{};
  box.halfExtents = Vec3(2.0F, 2.0F, 0.5F);
  return ((wall != rt::kInvalidEntity) && g_world->add_collider(wall, box))
             ? wall
             : rt::kInvalidEntity;
}

/// Rebuilds the World from what a save of it holds, as the editor's Play
/// does before the session's first frame.
bool rebuild_world() noexcept {
  std::unique_ptr<char[]> scene{};
  std::size_t size = 0U;
  return rt::save_scene(*g_world, &scene, &size) &&
         rt::load_scene(*g_world, scene.get(), size);
}

/// EXPECTATION: a stopped editor's Game view stands where the arm comes to
/// rest, after each edit to it or to what is in its way, and Play begins
/// there and stays there.
void check_arm_at_rest(engine::EnginePipeline &pipeline) noexcept {
  rt::reset_world(*g_world);
  rt::set_gravity(*g_world, 0.0F, 0.0F, 0.0F);
  const rt::Entity rig = add_rig();
  g_tests.check(rig != rt::kInvalidEntity, "a scene with a camera on an arm");
  const auto stands_at = [&pipeline](float distance) noexcept {
    return same(next_view(pipeline).position, Vec3(0.0F, 0.0F, distance));
  };
  g_tests.check(stands_at(kArmLength), "stopped, the arm has its length");
  g_tests.check(set_arm_length(rig, kLongArm) && stands_at(kLongArm),
                "it has its new length on the next frame");
  const rt::Entity wall = add_wall();
  const Vec3 before = next_view(pipeline).position;
  // The sweep finds the wall to about a tenth of a millimetre.
  g_tests.check((wall != rt::kInvalidEntity) &&
                    (std::fabs(before.z - kWallDistance) <= 1.0e-4F),
                "a wall in its way brings it in");
  g_tests.check(g_world->remove_collider(wall) && stands_at(kLongArm),
                "with the wall gone it is out again on the next frame");

  g_tests.check(rebuild_world(), "Play takes the scene over");
  g_playing = true;
  bool stays = true;
  for (int frame = 0; frame < 6; ++frame) {
    stays = stays && stands_at(kLongArm);
    stays = stays && (engine::core::get_engine_stats().fixedSteps == 1U);
  }
  g_tests.check(stays, "Play begins from the view the stopped editor showed");
  g_playing = false;
}

/// EXPECTATION: paused, a hand-over between two cameras keeps its pose
/// frame after frame; played on, it comes to the second camera.
void check_paused_hand_over(engine::EnginePipeline &pipeline) noexcept {
  rt::reset_world(*g_world);
  const rt::Entity first = add_camera(kFirstPlace, 1.0F, kFirstFov);
  const rt::Entity second = add_camera(kSecondPlace, 0.0F, kSecondFov);
  g_playing = true;
  Vec3 shown{};
  for (int frame = 0; frame < 4; ++frame) {
    shown = next_view(pipeline).position;
  }
  g_tests.check((first != rt::kInvalidEntity) &&
                    (second != rt::kInvalidEntity) && same(shown, kFirstPlace),
                "playing, the first camera is shown");
  g_tests.check(edit_camera(second,
                            [](rt::CameraComponent &camera) noexcept {
                              camera.priority = 2.0F;
                            }),
                "the second is preferred");
  for (int frame = 0; frame < 6; ++frame) {
    shown = next_view(pipeline).position;
  }
  g_playing = false;
  g_paused = true;
  const Vec3 held = next_view(pipeline).position;
  g_tests.check(same(held, shown) && (held.x > kFirstPlace.x) &&
                    (held.x < kSecondPlace.x),
                "paused on the way, the view is where the last step left it");
  bool still = true;
  for (int frame = 0; frame < 8; ++frame) {
    still = still && same(next_view(pipeline).position, held);
  }
  g_tests.check(still, "it stays there while the game is paused");
  g_paused = false;
  g_playing = true;
  const float onward = next_view(pipeline).position.x;
  g_tests.check((onward > held.x) && (onward < kSecondPlace.x),
                "played on, it goes on from there");
  for (int frame = 0; frame < 40; ++frame) {
    shown = next_view(pipeline).position;
  }
  // Forty steps' rounding of what is left of the way.
  constexpr float kRounding = 1.0e-4F;
  g_tests.check(std::fabs(shown.x - kSecondPlace.x) <= kRounding,
                "and comes to the second camera");
  g_playing = false;
}

/// Runs the checks on one pipeline; what a failed start says.
const char *run() noexcept {
  engine::EnginePipeline pipeline;
  const char *problem = nullptr;
  if (!pipeline.initialize(0U) || (g_world == nullptr)) {
    problem = "the pipeline starts";
  } else {
    static_cast<void>(engine::tests::set_cvar_int("r_max_fps", 0));
    check_switch_at_rest(pipeline);
    check_arm_at_rest(pipeline);
    check_paused_hand_over(pipeline);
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
  bridge.is_playing = &is_playing;
  bridge.is_paused = &is_paused;
  bridge.scene_view = &no_scene_view;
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
  return g_tests.finish("pipeline_camera_rest");
}
