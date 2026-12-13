// Verifies on a real render device that the debug overlay pass draws the
// frame's debug primitives into the presented image: a band of red debug
// lines across the middle of the view shows where the same view without
// them shows the sky. The overlay is a row of the
// frame pass set with state of its own (debug_overlay_pass.h); its unit
// suite checks the segments it streams against a fake device, and this one
// that they reach the screen.

#include "../gpu_scene_fixture.h"

#include "engine/core/debug_draw.h"

#include <cstdint>
#include <cstdio>

namespace {

using engine::tests::CapturedFrame;
using engine::runtime::World;

/// Frames a queued primitive lasts: past the frames a capture can take.
constexpr std::uint32_t kLifeFrames = 64U;
/// Parallel lines in the band, close enough to cover it in pixels.
constexpr int kBandLines = 60;

/// Queues a band of red lines across the view's middle, in the plane the
/// camera looks at.
void queue_primitives() noexcept {
  const engine::core::DebugColor red{1.0F, 0.0F, 0.0F, 1.0F};
  for (int i = 0; i < kBandLines; ++i) {
    const float y = -0.3F + (0.6F * static_cast<float>(i) /
                             static_cast<float>(kBandLines - 1));
    engine::core::debug_draw_line({-4.0F, y, 0.0F}, {4.0F, y, 0.0F}, red,
                                  kLifeFrames);
  }
}

/// How much redder than green the middle of `frame` is, in 8-bit levels:
/// a horizontal strip across the band, left of the view's centre.
double band_redness(const CapturedFrame &frame) noexcept {
  const std::uint32_t x0 = frame.width / 10U;
  const std::uint32_t x1 = frame.width / 4U;
  const std::uint32_t y0 = (frame.height / 2U) - (frame.height / 40U);
  const std::uint32_t y1 = (frame.height / 2U) + (frame.height / 40U);
  return engine::tests::mean_channel(frame, 2U, x0, y0, x1, y1) -
         engine::tests::mean_channel(frame, 1U, x0, y0, x1, y1);
}

int run(engine::EnginePipeline &pipeline, World &world) noexcept {
  if (!engine::tests::look_from(world, engine::math::Vec3(0.0F, 0.0F, 5.0F),
                                engine::math::Vec3(0.0F, 0.0F, 0.0F))) {
    return 10;
  }
  CapturedFrame without{};
  if (!engine::tests::settle_frames(pipeline, 3) ||
      !engine::tests::capture_presented_frame(
          pipeline, "debug_overlay_without.tga", &without)) {
    return 11;
  }
  queue_primitives();
  CapturedFrame with{};
  if (!engine::tests::settle_frames(pipeline, 3) ||
      !engine::tests::capture_presented_frame(
          pipeline, "debug_overlay_with.tga", &with)) {
    return 12;
  }
  const double before = band_redness(without);
  const double after = band_redness(with);
  std::printf("band redness: %.1f levels without the lines, %.1f with\n",
              before, after);
  // Red lines covering the strip push red far over green; the sky alone
  // keeps them within a few levels of each other.
  if (after < before + 60.0) {
    std::fprintf(stderr, "FAIL: the debug lines did not reach the image\n");
    return 13;
  }
  return 0;
}

} // namespace

int main() {
  return engine::tests::run_gpu_scene_test("debug_overlay_gpu_test", &run);
}
