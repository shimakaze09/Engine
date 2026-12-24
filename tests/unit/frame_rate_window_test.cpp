// Pins the frame rate and the memory the engine stats show
// (frame_rate_window.h): the last frame's own rate until half a second has
// been counted, then the average of each half second, which holds until the
// next one ends, and the process's memory from the first frame on.

#include "../test_harness.h"
#include "frame_rate_window.h"

#include <cmath>

namespace {

using engine::runtime::FrameRateWindow;
using engine::tests::TestContext;

/// The rates are ratios of small whole numbers: a rounding of the sum of 25
/// frame times and one of the narrowing to float.
bool near(float value, float expected) noexcept {
  return std::fabs(value - expected) <= (1e-5F * expected);
}

void check_rate(TestContext &test) {
  FrameRateWindow window{};
  test.check(window.fps() == 0.0F, "no frame, no rate");
  window.add(0.0);
  test.check(window.fps() == 0.0F, "a frame that took no time has none");
  window.add(10.0);
  test.check(near(window.fps(), 100.0F), "10 ms is 100 frames a second");
  window.add(40.0);
  test.check(near(window.fps(), 25.0F),
             "until half a second is counted the last frame's rate stands");
  // 450 ms in 18 frames, and the three before make 21 in 500 ms.
  for (int frame = 0; frame < 18; ++frame) {
    window.add(25.0);
  }
  test.check(near(window.fps(), 42.0F), "then the average of all of them does");
  window.add(100.0);
  test.check(near(window.fps(), 42.0F), "one slow frame leaves it alone");
  window.add(400.0);
  test.check(near(window.fps(), 4.0F), "until its own half second has ended");
}

void check_memory(TestContext &test) {
  FrameRateWindow window{};
  test.check(window.memory_mb() < 0.0F, "no frame, no memory");
  window.add(16.0);
  test.check(window.memory_mb() > 1.0F,
             "the first frame already says what the process holds");
}

} // namespace

int main() {
  TestContext test{};
  check_rate(test);
  check_memory(test);
  return test.finish("frame_rate_window");
}
