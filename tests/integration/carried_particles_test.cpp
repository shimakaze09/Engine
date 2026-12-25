// Verifies through the production pipeline that particles go with what carries
// their emitter (#1692). A step let them go where the carrier had stood one
// step earlier, and every frame until the next drew them in that one place, so
// they hung behind a moving carrier and shook against it.
//
// A body that slides and turns carries two emitters: one whose single dot
// rides along, and one that leaves a still dot in the world each step. The
// frame's draw list, which is what the renderer gets, is read after frames of
// one step, of several and of none, and of a paused game.

#include "../asset_root.h"
#include "../project_asset.h"
#include "../test_harness.h"

#include "engine/content/asset_identity.h"
#include "engine/core/engine_stats.h"
#include "engine/core/simulation_clock.h"
#include "engine/engine.h"
#include "engine/math/vec3.h"
#include "engine/math/vec4.h"
#include "engine/renderer/particle_draw.h"
#include "engine/runtime/editor_bridge.h"
#include "engine/runtime/engine_pipeline.h"
#include "engine/runtime/interpolated_transform.h"
#include "engine/runtime/particle_emitters.h"
#include "engine/runtime/physics_bridge.h"
#include "engine/runtime/scene_serializer.h"
#include "engine/runtime/world.h"
#include "engine/scripting/services/effects_services.h"
#include "runtime_binding.h"

#include <array>
#include <cstddef>
#include <cstdint>
#include <cstdio>

namespace {

namespace rt = engine::runtime;
using engine::math::Vec3;
using engine::math::Vec4;
using engine::renderer::ParticleBatch;
using engine::renderer::ParticleDrawList;
using engine::renderer::ParticleInstance;

constexpr const char *kRiderPath = "assets/carried_particles_rider.particles";
constexpr const char *kRiderGuid = "83f18559-8207-44e1-9455-760f7452c89b";
constexpr const char *kTrailPath = "assets/carried_particles_trail.particles";
constexpr const char *kTrailGuid = "6024e460-a6e3-4708-b7fb-2ab6713315cf";
/// Each emitter's dots; how wide they are tells them apart in a draw list.
constexpr engine::tests::StillDots kRiderDots{.atOnce = 1, .size = 0.5F};
constexpr engine::tests::StillDots kTrailDots{.perSecond = 60, .size = 0.25F};

engine::tests::TestContext g_tests;
rt::World *g_world = nullptr;
bool g_paused = false;

void take_world(rt::World *world) noexcept { g_world = world; }
bool is_playing() noexcept { return !g_paused; }
bool is_paused() noexcept { return g_paused; }

/// The run's emitters, null while none are bound.
const rt::ParticleEmitters *emitters() noexcept {
  const auto *effects = engine::scripting::runtime_binding().effectsServices;
  return (effects != nullptr) ? static_cast<const rt::ParticleEmitters *>(
                                    effects->particleEmitters)
                              : nullptr;
}

/// What the body carries.
struct Ride final {
  rt::Entity rider = rt::kInvalidEntity;
  rt::Entity trail = rt::kInvalidEntity;
};

rt::Entity add_emitter(rt::Entity carrier, const Vec3 &seat, const char *guid,
                       bool worldSpace) noexcept {
  rt::ParticleEmitterComponent emitter{};
  emitter.seed = 7U;
  emitter.worldSpace = worldSpace;
  rt::Transform pose{};
  pose.position = seat;
  pose.parentId = g_world->persistent_id(carrier);
  const rt::Entity entity = g_world->create_scene_object(pose);
  return (engine::content::parse_asset_guid(guid, &emitter.systemRef.guid) &&
          g_world->add_particle_emitter(entity, emitter))
             ? entity
             : rt::kInvalidEntity;
}

/// Runs a frame that gives the game `steps` fixed steps of time, and whether
/// it ran `whole` of them.
bool run_frame(engine::EnginePipeline &pipeline, double steps,
               std::uint32_t whole) noexcept {
  return pipeline.set_frame_delta_override(steps *
                                           engine::core::kFixedDeltaSeconds) &&
         pipeline.execute_frame() &&
         (engine::core::get_engine_stats().fixedSteps == whole);
}

/// Runs a frame of a paused game, which carries no part of a step over into
/// the frames after it.
bool run_paused_frame(engine::EnginePipeline &pipeline) noexcept {
  g_paused = true;
  const bool ran = run_frame(pipeline, 1.0, 0U);
  g_paused = false;
  return ran;
}

/// Empties the World and sends a new body on its way with both emitters, at
/// the start of a step.
bool set_out(engine::EnginePipeline &pipeline, Ride *out) noexcept {
  rt::reset_world(*g_world);
  rt::set_gravity(*g_world, 0.0F, 0.0F, 0.0F);
  rt::RigidBody body{};
  body.velocity = Vec3(6.0F, 0.0F, 1.5F);
  body.angularVelocity = Vec3(0.0F, 4.0F, 0.0F);
  body.inertiaAuthored = true;
  const rt::Entity carrier = g_world->create_scene_object(rt::Transform{});
  if (!g_world->add_rigid_body(carrier, body)) {
    return false;
  }
  out->rider = add_emitter(carrier, Vec3(0.5F, 1.0F, 0.25F), kRiderGuid, false);
  out->trail =
      add_emitter(carrier, Vec3(-0.5F, 0.5F, -0.75F), kTrailGuid, true);
  return (out->rider != rt::kInvalidEntity) &&
         (out->trail != rt::kInvalidEntity) && run_paused_frame(pipeline);
}

/// How far between the last two steps the last frame was drawn.
float frame_moment() noexcept {
  return engine::core::get_engine_stats().interpolationAlpha;
}

/// Where a mesh on `entity` is drawn `alpha` of the way through the last step.
Vec3 mesh_place(rt::Entity entity, float alpha) noexcept {
  const rt::WorldTransform *now = g_world->get_world_transform_read_ptr(entity);
  if (now == nullptr) {
    return Vec3();
  }
  const Vec4 place =
      rt::interpolated_world_matrix(*g_world, entity, *now, alpha).columns[3];
  return Vec3(place.x, place.y, place.z);
}

/// The last frame's dots of one size, oldest first.
struct Dots final {
  const ParticleInstance *first = nullptr;
  std::uint32_t count = 0U;
};

Dots dots_drawn(float size) noexcept {
  const ParticleDrawList &list = emitters()->draw_list();
  for (std::size_t i = 0U; i < list.batchCount; ++i) {
    const ParticleBatch &batch = list.batches[i];
    const ParticleInstance *first = list.instances + batch.firstInstance;
    if (first->positionSize.w == size) {
      return Dots{first, batch.instanceCount};
    }
  }
  return Dots{};
}

bool same_place(const Vec3 &a, const Vec3 &b) noexcept {
  return (a.x == b.x) && (a.y == b.y) && (a.z == b.z);
}

/// Whether `dot` is drawn at `place`, to the bit: it does not move by itself.
bool is_at(const ParticleInstance &dot, const Vec3 &place) noexcept {
  const Vec4 &at = dot.positionSize;
  if (same_place(Vec3(at.x, at.y, at.z), place)) {
    return true;
  }
  std::fprintf(stderr, "a dot at (%.6f, %.6f, %.6f), not (%.6f, %.6f, %.6f)\n",
               static_cast<double>(at.x), static_cast<double>(at.y),
               static_cast<double>(at.z), static_cast<double>(place.x),
               static_cast<double>(place.y), static_cast<double>(place.z));
  return false;
}

/// Whether the rider's one dot is drawn where a mesh in its place is.
bool rides_along(const Ride &ride) noexcept {
  const Dots dots = dots_drawn(kRiderDots.size);
  return (dots.count == 1U) &&
         is_at(*dots.first, mesh_place(ride.rider, frame_moment()));
}

/// EXPECTATION: a dot that rides along is drawn where a mesh in its place is
/// on every frame, whether that ran several steps, one or none.
void check_riding(engine::EnginePipeline &pipeline) {
  struct Frame final {
    double steps;
    std::uint32_t whole;
  };
  // Half a step and then three quarters of one are left over before these.
  constexpr std::array<Frame, 5> kFrames = {
      {{0.5, 1U}, {0.125, 0U}, {3.5, 3U}, {0.0625, 0U}, {1.0, 1U}}};
  Ride ride{};
  g_tests.check(set_out(pipeline, &ride), "a body sets out with two emitters");
  g_tests.check(run_frame(pipeline, 1.5, 1U) &&
                    (dots_drawn(kRiderDots.size).count == 0U) &&
                    run_frame(pipeline, 0.25, 0U) &&
                    (dots_drawn(kRiderDots.size).count == 0U),
                "a dot is not there before the step that lets it go has ended");
  for (const Frame &frame : kFrames) {
    g_tests.check(run_frame(pipeline, frame.steps, frame.whole),
                  "a frame runs the steps its time holds");
    g_tests.check(!same_place(mesh_place(ride.rider, frame_moment()),
                              mesh_place(ride.rider, 1.0F)),
                  "the frame falls between two steps");
    g_tests.check(rides_along(ride),
                  "a riding dot is drawn where a mesh in its place is");
  }
}

/// EXPECTATION: each step leaves its dot where the emitter stands when it
/// ends, and there it stays.
void check_trail(engine::EnginePipeline &pipeline) {
  Ride ride{};
  std::array<Vec3, 12> places{};
  bool frames = set_out(pipeline, &ride);
  bool left = true;
  const auto left_at_places = [&places](std::size_t count) noexcept {
    const Dots dots = dots_drawn(kTrailDots.size);
    bool all = dots.count == count;
    for (std::size_t i = 0U; all && (i < count); ++i) {
      all = is_at(dots.first[i], places[i]);
    }
    return all;
  };
  for (std::size_t i = 0U; i < places.size(); ++i) {
    frames = frames && run_frame(pipeline, 1.0, 1U);
    places[i] = mesh_place(ride.trail, 1.0F);
    left = left && left_at_places(i);
  }
  g_tests.check(frames, "every frame runs one step");
  g_tests.check(left,
                "a trail lies where its emitter stood at each step's end");
  g_tests.check(run_paused_frame(pipeline) && left_at_places(places.size()),
                "a paused frame shows the last step's dot too");
}

/// What both emitters hold after some steps.
struct Pools final {
  std::uint64_t rider = 0U;
  std::uint64_t trail = 0U;
};

bool hold_after(engine::EnginePipeline &pipeline, int frames,
                std::uint32_t stepsEach, Pools *out) noexcept {
  Ride ride{};
  bool ran = set_out(pipeline, &ride);
  for (int i = 0; i < frames; ++i) {
    ran = ran && run_frame(pipeline, static_cast<double>(stepsEach), stepsEach);
  }
  const rt::ParticlePool *rider = emitters()->pool_of(ride.rider);
  const rt::ParticlePool *trail = emitters()->pool_of(ride.trail);
  if (!ran || (rider == nullptr) || (trail == nullptr) ||
      (trail->alive_count() !=
       (static_cast<std::uint32_t>(frames) * stepsEach))) {
    return false;
  }
  out->rider = rider->state_hash();
  out->trail = trail->state_hash();
  return true;
}

/// EXPECTATION: how many steps a frame runs changes nothing about them: a
/// replay on a slower computer repeats the same particles.
void check_steps_per_frame(engine::EnginePipeline &pipeline) {
  Pools ones{};
  Pools eights{};
  g_tests.check(hold_after(pipeline, 16, 1U, &ones) &&
                    hold_after(pipeline, 2, 8U, &eights),
                "sixteen steps run in sixteen frames and in two");
  g_tests.check((ones.rider == eights.rider) && (ones.trail == eights.trail),
                "the same steps leave the same particles");
}

/// EXPECTATION: a paused game shows the pose its last step ended in, and so
/// does the frame it goes on in until the next step, particles and all.
void check_pause(engine::EnginePipeline &pipeline) {
  Ride ride{};
  g_tests.check(set_out(pipeline, &ride) && run_frame(pipeline, 3.5, 3U) &&
                    rides_along(ride) &&
                    (dots_drawn(kTrailDots.size).count == 2U),
                "a frame shows two of three steps' dots");
  const Vec3 end = mesh_place(ride.rider, 1.0F);
  const auto at_the_end = [&ride, &end]() noexcept {
    return rides_along(ride) &&
           is_at(*dots_drawn(kRiderDots.size).first, end) &&
           (dots_drawn(kTrailDots.size).count == 3U);
  };
  g_tests.check(run_paused_frame(pipeline) && at_the_end(),
                "a paused frame shows the last step's end");
  g_tests.check(run_frame(pipeline, 0.25, 0U) && (frame_moment() < 1.0F) &&
                    at_the_end(),
                "a resumed frame without a step still shows it");
  g_tests.check(run_frame(pipeline, 1.0, 1U) && rides_along(ride) &&
                    !same_place(mesh_place(ride.rider, frame_moment()), end),
                "the next step goes on from there");
}

/// EXPECTATION: an emitter's dots go with it, on the very next frame.
void check_gone(engine::EnginePipeline &pipeline) {
  Ride ride{};
  g_tests.check(set_out(pipeline, &ride) && run_frame(pipeline, 2.5, 2U) &&
                    rides_along(ride),
                "the dot rides along");
  g_tests.check(g_world->destroy_entity(ride.rider) &&
                    run_frame(pipeline, 0.25, 0U) &&
                    (dots_drawn(kRiderDots.size).count == 0U) &&
                    (dots_drawn(kTrailDots.size).count == 1U),
                "a frame without a step shows no dot of a destroyed emitter");
}

void check_all(engine::EnginePipeline &pipeline) {
  if (emitters() == nullptr) {
    g_tests.fail("the run binds its emitters");
    return;
  }
  check_riding(pipeline);
  check_trail(pipeline);
  check_steps_per_frame(pipeline);
  check_pause(pipeline);
  check_gone(pipeline);
}

/// Starts the engine without a window or a device and hands its pipeline to
/// check_all.
bool run_checks() {
  rt::EditorBridge bridge{};
  bridge.set_world = &take_world;
  bridge.is_playing = &is_playing;
  bridge.is_paused = &is_paused;
  rt::set_editor_bridge(&bridge);
  engine::EngineConfig config{};
  config.core.platform.headless = true;
  if (!engine::bootstrap(config)) {
    return false;
  }
  bool ran = false;
  {
    engine::EnginePipeline pipeline;
    ran = pipeline.initialize(0U) && (g_world != nullptr);
    if (ran) {
      check_all(pipeline);
    }
    pipeline.teardown();
  }
  engine::shutdown();
  return ran;
}

} // namespace

int main() {
  if (!engine::tests::enter_asset_root()) {
    std::fprintf(stderr, "FAIL: assets\n");
    return 1;
  }
  const engine::tests::ProjectAsset rider(
      kRiderPath, kRiderGuid, engine::tests::still_dots_text(kRiderDots));
  const engine::tests::ProjectAsset trail(
      kTrailPath, kTrailGuid, engine::tests::still_dots_text(kTrailDots));
  g_tests.check(rider.written() && trail.written(), "the assets are written");
  g_tests.check(run_checks(), "the engine starts");
  return g_tests.finish("carried_particles");
}
