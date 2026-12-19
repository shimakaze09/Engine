// Pins the bloom chain's layout (#1593): the last level is
// kBloomLastLevelHeight tall at every drawable size, each level above it
// is twice the one below, the top level is the tallest such level within
// half the drawable, and widths follow the drawable's aspect. That keeps
// the glow, which the last level sets, the same share of the view from a
// 150-pixel-tall view (800 x 600 at render scale 0.25) to a 16,384-tall
// one. The drawn frames are engine_integration_bloom_extent_gpu.

#include "bloom_pass_state.h"

#include <cstdio>

namespace {

using engine::renderer::bloom_chain_layout;
using engine::renderer::BloomChainLayout;
using engine::renderer::kBloomLastLevelHeight;
using engine::renderer::kBloomMaxLevels;

int g_failures = 0;

#define CHECK(cond, msg)                                                       \
  do {                                                                         \
    if (!(cond)) {                                                             \
      std::fprintf(stderr, "FAIL: %s (line %d)\n", (msg), __LINE__);           \
      ++g_failures;                                                            \
    }                                                                          \
  } while (false)

/// `rows` x `width / height`, rounded to the nearest column, at least 1.
int expected_width(int rows, int width, int height) noexcept {
  const long long scaled = static_cast<long long>(rows) * width * 2 + height;
  const int columns = static_cast<int>(scaled / (2LL * height));
  return (columns > 0) ? columns : 1;
}

/// Checks every rule of the layout for one drawable size, and the level
/// count and top height it must reach.
void check_layout(int width, int height, int levels, int top) noexcept {
  const BloomChainLayout layout = bloom_chain_layout(width, height);
  std::printf("%dx%d: %d levels, top %dx%d, last %dx%d\n", width, height,
              layout.levelCount, layout.widths[0], layout.heights[0],
              layout.widths[layout.levelCount - 1],
              layout.heights[layout.levelCount - 1]);
  CHECK(layout.levelCount == levels, "the level count");
  CHECK(layout.heights[0] == top, "the top level's height");
  CHECK(layout.heights[layout.levelCount - 1] == kBloomLastLevelHeight,
        "the last level is the fixed height");
  for (int i = 0; i < layout.levelCount; ++i) {
    if (i > 0) {
      CHECK(layout.heights[i - 1] == 2 * layout.heights[i],
            "each level is twice the one below");
    }
    CHECK(layout.widths[i] == expected_width(layout.heights[i], width, height),
          "the width follows the aspect");
  }
  for (int i = layout.levelCount; i < kBloomMaxLevels; ++i) {
    CHECK((layout.widths[i] == 0) && (layout.heights[i] == 0),
          "levels past the count are empty");
  }
}

/// The drawable sizes from 800 x 600 at render scale 0.25 to 8K at 1:
/// the top level is within half the drawable and its double is not.
void test_sizes_from_small_to_8k() noexcept {
  check_layout(200, 150, 3, 64);
  check_layout(400, 300, 4, 128);
  check_layout(800, 600, 5, 256);
  check_layout(320, 180, 3, 64);
  check_layout(1280, 720, 5, 256);
  check_layout(1920, 1080, 6, 512);
  check_layout(2560, 1440, 6, 512);
  check_layout(3840, 2160, 7, 1024);
  check_layout(7680, 4320, 8, 2048);
}

/// The ratio of drawable to top level stays in [2, 4) wherever the
/// ladder has room, so the bright pass's four taps cover each texel.
void test_top_level_ratio() noexcept {
  for (int height = 64; height <= 16384; ++height) {
    const BloomChainLayout layout = bloom_chain_layout(height, height);
    const int top = layout.heights[0];
    CHECK((top * 2 <= height) && (top * 4 > height),
          "the drawable is 2 to 4 times the top level");
  }
}

/// Edges: a view under 64 tall keeps the one last level, a degenerate
/// size reads as 1 x 1, and a drawable past 16,384 stops at the cap.
void test_edges() noexcept {
  check_layout(40, 30, 1, kBloomLastLevelHeight);
  check_layout(1, 1, 1, kBloomLastLevelHeight);
  const BloomChainLayout zero = bloom_chain_layout(0, -4);
  CHECK((zero.levelCount == 1) && (zero.widths[0] == 16) &&
            (zero.heights[0] == 16),
        "a degenerate drawable lays out as 1 x 1");
  check_layout(1, 4000, 7, 1024);
  CHECK(bloom_chain_layout(1, 4000).widths[6] == 1,
        "a level's width is at least 1");
  check_layout(16384, 16384, kBloomMaxLevels, 8192);
  check_layout(100000, 100000, kBloomMaxLevels, 8192);
}

} // namespace

int main() {
  test_sizes_from_small_to_8k();
  test_top_level_ratio();
  test_edges();
  if (g_failures != 0) {
    std::fprintf(stderr, "bloom_chain_layout_test: %d failure(s)\n",
                 g_failures);
    return 1;
  }
  std::printf("bloom_chain_layout_test: all checks passed\n");
  return 0;
}
