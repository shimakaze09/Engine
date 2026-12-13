// Holds the device calls each draw costs inside the budget recorded beside
// the render device's contract (kDeviceCallsPerDrawBudget, render_device.h).
// RenderDevice is a table of function pointers, so every program and
// texture bind, parameter upload and draw is an indirect call; the
// renderer's hot path is allowed them with a budget (CLAUDE.md), and this
// is the budget's check. A grid of cubes, each its own material so none
// shares an instanced batch, is drawn under a shadowed sun at one size and
// at twice that, on the forward and the deferred path; the calls the
// second grid adds, over the draws it adds, is what one more draw costs
// across every pass that draws it (the shadow cascades, the G-buffer or
// the forward pass), with the frame's fixed passes cancelled out. Each
// measurement is printed, so a change that moves it shows by how much.
//
// A device that counts no calls is a stated skip.

#include "../gpu_scene_fixture.h"

#include "engine/renderer/command_buffer.h"
#include "engine/renderer/render_device.h"

#include <cstdint>
#include <cstdio>

namespace {

using engine::runtime::Entity;
using engine::runtime::kInvalidEntity;
using engine::runtime::World;

/// Cubes in the first grid; the second has twice as many.
constexpr int kGridSide = 4;

/// The calls and draws of the last frame the device finished.
struct FrameCalls final {
  std::uint64_t calls = 0U;
  std::uint64_t draws = 0U;
};

FrameCalls last_frame_calls() noexcept {
  const engine::renderer::RendererFrameStats stats =
      engine::renderer::renderer_get_last_frame_stats();
  return FrameCalls{static_cast<std::uint64_t>(stats.deviceBinds) +
                        stats.deviceParamUploads + stats.deviceDraws,
                    stats.deviceDraws};
}

/// Adds a `kGridSide` x `kGridSide` grid of cubes at height `row`, each a
/// colour of its own.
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

/// The calls one more draw adds on the path `r_deferred` names: the
/// difference a second grid makes, over the draws it adds. Negative when
/// the second grid added no draws.
double calls_per_draw(engine::EnginePipeline &pipeline, World &world,
                      bool deferred, FrameCalls *outOne,
                      FrameCalls *outTwo) noexcept {
  engine::tests::checked(engine::core::cvar_set_bool("r_deferred", deferred),
                         "r_deferred");
  engine::runtime::reset_world(world);
  engine::runtime::LightComponent sun{};
  sun.direction = engine::math::Vec3(0.3F, -1.0F, 0.2F);
  const Entity light = world.create_scene_object();
  if ((light == kInvalidEntity) || !world.add_light_component(light, sun) ||
      !engine::tests::look_from(world, engine::math::Vec3(0.0F, 6.0F, 9.0F),
                                engine::math::Vec3(0.0F, 0.5F, 0.0F)) ||
      !add_grid(world, 0.0F) || !engine::tests::settle_frames(pipeline, 4)) {
    return -1.0;
  }
  *outOne = last_frame_calls();
  if (!add_grid(world, 1.25F) || !engine::tests::settle_frames(pipeline, 4)) {
    return -1.0;
  }
  *outTwo = last_frame_calls();
  if (outTwo->draws <= outOne->draws) {
    return -1.0;
  }
  return static_cast<double>(outTwo->calls - outOne->calls) /
         static_cast<double>(outTwo->draws - outOne->draws);
}

int check_path(engine::EnginePipeline &pipeline, World &world, bool deferred,
               const char *name) noexcept {
  FrameCalls one{};
  FrameCalls two{};
  const double perDraw = calls_per_draw(pipeline, world, deferred, &one, &two);
  std::printf("%s: %llu calls over %llu draws, then %llu over %llu; "
              "%.2f calls per added draw (budget %u)\n",
              name, static_cast<unsigned long long>(one.calls),
              static_cast<unsigned long long>(one.draws),
              static_cast<unsigned long long>(two.calls),
              static_cast<unsigned long long>(two.draws), perDraw,
              engine::renderer::kDeviceCallsPerDrawBudget);
  if (perDraw < 0.0) {
    std::fprintf(stderr, "FAIL: %s: the second grid drew nothing more\n", name);
    return 1;
  }
  if (perDraw >
      static_cast<double>(engine::renderer::kDeviceCallsPerDrawBudget)) {
    std::fprintf(stderr,
                 "FAIL: %s: one more draw costs %.2f device calls, past the "
                 "budget of %u\n",
                 name, perDraw, engine::renderer::kDeviceCallsPerDrawBudget);
    return 1;
  }
  return 0;
}

int run(engine::EnginePipeline &pipeline, World &world) noexcept {
  FrameCalls one{};
  FrameCalls two{};
  if (calls_per_draw(pipeline, world, false, &one, &two) < 0.0) {
    return 10;
  }
  if (one.calls == 0U) {
    std::printf("SKIPPED: the render device counts no calls\n");
    return 0;
  }
  if (check_path(pipeline, world, false, "forward") != 0) {
    return 11;
  }
  if (check_path(pipeline, world, true, "deferred") != 0) {
    return 12;
  }
  return 0;
}

} // namespace

int main() {
  return engine::tests::run_gpu_scene_test("device_call_budget_gpu_test", &run);
}
