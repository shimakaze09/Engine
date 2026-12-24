// Regression for #765: a Reflection Probe could be added, configured and
// saved, and nothing in the frame read it, so a placed probe changed
// nothing. The pipeline now hands every probe to the renderer each frame
// and render prep keeps the draws a probe's capture reaches; those checks
// hold in every build. Where the renderer has a backend (a build with
// cooked shaders), the Game view's flush also captures and bakes the
// probe, and a view whose camera is inside the probe's box is lit by it.
// Without one there is nothing to bake, and those checks are left to the
// fake-device unit test and the GPU suite, which cover them in any build
// that can. Full production bootstrap, headless, on the null render
// device.

#include "../builtin_mesh_fixture.h"

#include "../asset_root.h"
#include "command_buffer_test_hooks.h"
#include "engine/core/engine_stats.h"
#include "engine/engine.h"
#include "engine/math/vec3.h"
#include "engine/renderer/camera.h"
#include "engine/renderer/command_buffer.h"
#include "engine/runtime/editor_bridge.h"
#include "engine/runtime/engine_pipeline.h"
#include "engine/runtime/world.h"
#include "reflection_probes_test_hooks.h"

#include <chrono>
#include <cstdio>
#include <thread>

namespace {

engine::runtime::World *g_world = nullptr;

void capture_world(engine::runtime::World *world) noexcept { g_world = world; }
bool bridge_is_playing() noexcept { return true; }
bool bridge_is_paused() noexcept { return false; }

/// Runs one playing frame guaranteed to simulate at least one fixed step.
bool ticking_frame(engine::EnginePipeline &pipeline) noexcept {
  std::this_thread::sleep_for(std::chrono::milliseconds(20));
  return pipeline.execute_frame();
}

bool same_point(const engine::math::Vec3 &a,
                const engine::math::Vec3 &b) noexcept {
  return (a.x == b.x) && (a.y == b.y) && (a.z == b.z);
}

/// Runs frames until the probe at request 0 has been baked `bakes` times;
/// probes bake one per frame, so a few frames always suffice.
bool bake_settles(engine::EnginePipeline &pipeline, std::uint32_t bakes,
                  engine::renderer::ReflectionProbeStatus *out) noexcept {
  for (int frame = 0; frame < 4; ++frame) {
    if (!ticking_frame(pipeline) ||
        !engine::renderer::get_reflection_probe_status(0U, out)) {
      return false;
    }
    if (out->bakeCount >= bakes) {
      return true;
    }
  }
  return false;
}

/// True when request 0 is the probe at `at` with the suite's settings.
bool requested_as_authored(const engine::math::Vec3 &at,
                           engine::runtime::PersistentId id) noexcept {
  engine::renderer::ReflectionProbeRequest request{};
  return (engine::renderer::reflection_probe_request_count() == 1U) &&
         engine::renderer::get_reflection_probe_request(0U, &request) &&
         (request.id == id) && same_point(request.position, at) &&
         same_point(
             request.boxMin,
             engine::math::sub(at, engine::math::Vec3(20.0F, 20.0F, 20.0F))) &&
         same_point(
             request.boxMax,
             engine::math::add(at, engine::math::Vec3(20.0F, 20.0F, 20.0F))) &&
         (request.captureDistance == 15.0F) && (request.faceSize == 64U) &&
         (request.mipLevels == 3U) && (request.irradianceFaceSize == 16U);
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
  bridge.is_playing = &bridge_is_playing;
  bridge.is_paused = &bridge_is_paused;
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
      pipeline.teardown();
      engine::shutdown();
      return 3;
    }
    if ((engine::tests::add_builtin_cube(*g_world, engine::math::Vec3()) ==
         engine::runtime::kInvalidEntity) ||
        !ticking_frame(pipeline) || !ticking_frame(pipeline)) {
      result = 4;
    }
    // A build without cooked shaders has no renderer backend: its views
    // render nothing, so no probe can be captured.
    const bool backend = engine::renderer::render_view_frame_count(
                             engine::renderer::RenderViewId::Game) > 0U;
    if (!backend) {
      std::printf("note: no renderer backend (no cooked shaders in this "
                  "build); bake and selection are covered by "
                  "engine_unit_reflection_probe_bake and "
                  "engine_integration_reflection_probe_gpu\n");
    }

    // A cube behind the camera: the main camera culls it.
    const engine::renderer::CameraState cam =
        engine::renderer::get_active_camera();
    const engine::math::Vec3 forward =
        engine::math::normalize(engine::math::sub(cam.target, cam.position));
    const engine::math::Vec3 behind =
        engine::math::sub(cam.position, engine::math::mul(forward, 12.0F));
    if ((result == 0) && ((engine::tests::add_builtin_cube(*g_world, behind) ==
                           engine::runtime::kInvalidEntity) ||
                          !ticking_frame(pipeline))) {
      result = 5;
    }
    const engine::core::EngineStats before = engine::core::get_engine_stats();
    if ((result == 0) &&
        ((engine::renderer::reflection_probe_request_count() != 0U) ||
         (before.reflectionProbeDraws != 0U) ||
         (engine::renderer::active_reflection_probe(
              engine::renderer::RenderViewId::Game) != -1))) {
      std::fprintf(stderr, "FAIL: probe state without a probe\n");
      result = 6;
    }

    // A probe midway between the camera and the hidden cube, its box
    // around the camera and its capture reaching the cube.
    const engine::math::Vec3 probeAt =
        engine::math::sub(cam.position, engine::math::mul(forward, 6.0F));
    engine::runtime::Transform probeTransform{};
    probeTransform.position = probeAt;
    engine::runtime::ReflectionProbeComponent probe{};
    probe.boxExtents = engine::math::Vec3(20.0F, 20.0F, 20.0F);
    probe.radius = 15.0F;
    probe.prefilteredResolution = 64U;
    probe.mipLevels = 3U;
    probe.irradianceResolution = 16U;
    const engine::runtime::Entity probeEntity =
        (result == 0) ? g_world->create_scene_object(probeTransform)
                      : engine::runtime::kInvalidEntity;
    if ((result == 0) &&
        ((probeEntity == engine::runtime::kInvalidEntity) ||
         !g_world->add_reflection_probe_component(probeEntity, probe) ||
         !ticking_frame(pipeline))) {
      result = 7;
    }
    const engine::runtime::PersistentId probeId =
        (result == 0) ? g_world->persistent_id(probeEntity) : 0U;
    if ((result == 0) && !requested_as_authored(probeAt, probeId)) {
      std::fprintf(stderr, "FAIL: the renderer was not handed the probe as "
                           "authored\n");
      result = 8;
    }
    const engine::core::EngineStats withProbe =
        engine::core::get_engine_stats();
    if ((result == 0) && (withProbe.reflectionProbeDraws != 1U)) {
      std::fprintf(stderr,
                   "FAIL: the draw only the probe sees was not kept for it "
                   "(%u)\n",
                   withProbe.reflectionProbeDraws);
      result = 9;
    }
    if ((result == 0) && (withProbe.captureOnlyDraws != 0U)) {
      std::fprintf(stderr, "FAIL: a probe draw counted as a capture draw\n");
      result = 10;
    }

    // The bake, where there is a backend to bake with.
    engine::renderer::ReflectionProbeStatus status{};
    if ((result == 0) && backend) {
      if (!bake_settles(pipeline, 1U, &status) || !status.baked ||
          !same_point(status.capturePosition, probeAt) ||
          (status.faceSize != 64U) || (status.mipLevels != 3U) ||
          (status.irradianceFaceSize != 16U)) {
        std::fprintf(stderr, "FAIL: the probe was not baked as authored\n");
        result = 11;
      } else if (engine::renderer::active_reflection_probe(
                     engine::renderer::RenderViewId::Game) != 0) {
        std::fprintf(stderr,
                     "FAIL: the camera inside the probe's box is not lit by "
                     "it\n");
        result = 12;
      }
    }
    // An unchanged probe is not captured again.
    if ((result == 0) && backend) {
      const std::uint32_t bakes = status.bakeCount;
      if (!ticking_frame(pipeline) || !ticking_frame(pipeline) ||
          !engine::renderer::get_reflection_probe_status(0U, &status) ||
          (status.bakeCount != bakes)) {
        std::fprintf(stderr, "FAIL: an unchanged probe was captured again\n");
        result = 13;
      }
    }

    // A moved probe is requested, and where there is a backend captured
    // again, from where it now stands.
    const engine::math::Vec3 movedTo =
        engine::math::add(probeAt, engine::math::Vec3(0.0F, 1.0F, 0.0F));
    if (result == 0) {
      engine::runtime::Transform moved = probeTransform;
      moved.position = movedTo;
      const std::uint32_t bakes = status.bakeCount;
      if (!g_world->add_transform(probeEntity, moved) ||
          !ticking_frame(pipeline) ||
          !requested_as_authored(movedTo, probeId)) {
        std::fprintf(stderr, "FAIL: a moved probe's request did not follow "
                             "it\n");
        result = 14;
      } else if (backend && (!bake_settles(pipeline, bakes + 1U, &status) ||
                             !same_point(status.capturePosition, movedTo))) {
        std::fprintf(stderr, "FAIL: a moved probe was not captured again\n");
        result = 15;
      }
    }

    // A camera outside every box is lit by the sky.
    if ((result == 0) && backend) {
      engine::runtime::ReflectionProbeComponent small = probe;
      small.boxExtents = engine::math::Vec3(0.5F, 0.5F, 0.5F);
      if (!g_world->add_reflection_probe_component(probeEntity, small) ||
          !bake_settles(pipeline, status.bakeCount + 1U, &status) ||
          (engine::renderer::active_reflection_probe(
               engine::renderer::RenderViewId::Game) != -1)) {
        std::fprintf(stderr,
                     "FAIL: a camera outside the probe's box is lit by it\n");
        result = 16;
      }
    }

    // Removing the probe removes its request.
    if (result == 0) {
      if (!g_world->remove_reflection_probe_component(probeEntity) ||
          !ticking_frame(pipeline) ||
          (engine::renderer::reflection_probe_request_count() != 0U)) {
        std::fprintf(stderr, "FAIL: a removed probe is still requested\n");
        result = 17;
      }
    }
    pipeline.teardown();
  }

  engine::shutdown();
  if (result == 0) {
    std::puts("pipeline_reflection_probe_test passed");
  }
  return result;
}
