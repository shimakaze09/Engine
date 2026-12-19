// Declares the bloom pass's state: its three programs (the bright pass
// that keeps what is over the threshold, and the filters that take it down
// a mip chain and back up) and their parameters, and the chain each render
// view keeps for it, both kept by the frame pass set. The pass itself is
// bloom_pass.h.

#pragma once

#include "engine/renderer/render_device.h"
#include "engine/renderer/shader_system.h"

#include <cstdint>

namespace engine::renderer {

/// One of the pass's fullscreen programs: what it reads, and the one value
/// it takes, the threshold for the bright pass and the input's texel size
/// for the filters.
struct BloomProgram final {
  ShaderProgramHandle shader{};
  DeviceProgramHandle program{};
  ShaderParam input{};
  ShaderParam value{};
};

/// The pass's programs, shared by every view.
struct BloomPassResources final {
  bool available = false;
  BloomProgram threshold{};
  BloomProgram downsample{};
  BloomProgram upsample{};
};

/// The height, in texels, of the chain's last and widest level at every
/// drawable size. The glow's extent is set by this level, so fixing its
/// height makes the glow the same share of the view from 800 x 600 to 8K
/// and at every render scale, as Unreal sizes its bloom in percent of the
/// screen. Sixteen is the last level the old fixed six-level chain had at
/// 1080p, so that size keeps its look.
inline constexpr int kBloomLastLevelHeight = 16;

/// The most levels a chain can have: a top level 8,192 texels tall, for a
/// drawable 16,384 tall.
inline constexpr int kBloomMaxLevels = 10;

/// The levels of the chain for one drawable size. Level i is
/// `kBloomLastLevelHeight << (levelCount - 1 - i)` tall, so every level
/// keeps one height relative to the view whatever the drawable's size; the
/// top level is the tallest such level within half the drawable, so the
/// bright pass reduces the image by 2 to 4 times. Widths follow the
/// drawable's aspect.
struct BloomChainLayout final {
  int levelCount = 1;
  int widths[kBloomMaxLevels] = {};
  int heights[kBloomMaxLevels] = {};
};

/// The chain for a `width` x `height` drawable. A drawable under 64 tall
/// still gets the last level, so a tiny view keeps the same glow.
constexpr BloomChainLayout bloom_chain_layout(int width, int height) noexcept {
  BloomChainLayout layout{};
  const int safeWidth = (width > 0) ? width : 1;
  const int safeHeight = (height > 0) ? height : 1;
  int top = kBloomLastLevelHeight;
  while ((layout.levelCount < kBloomMaxLevels) &&
         (top * 2 <= safeHeight / 2)) {
    top *= 2;
    ++layout.levelCount;
  }
  for (int i = 0; i < layout.levelCount; ++i) {
    const std::int64_t rows = top >> i;
    const std::int64_t columns =
        (rows * safeWidth * 2 + safeHeight) / (std::int64_t{2} * safeHeight);
    layout.heights[i] = static_cast<int>(rows);
    layout.widths[i] = (columns > 0) ? static_cast<int>(columns) : 1;
  }
  return layout;
}

/// One view's bloom chain, every level RGBA16F, its first `levelCount`
/// levels in use, and the drawable size it was made for, kept after a
/// failed creation too, so a size that failed is not tried again every
/// frame.
struct BloomViewTargets final {
  DeviceTextureHandle textures[kBloomMaxLevels] = {};
  RenderTargetHandle targets[kBloomMaxLevels] = {};
  int widths[kBloomMaxLevels] = {};
  int heights[kBloomMaxLevels] = {};
  int levelCount = 0;
  int allocatedWidth = 0;
  int allocatedHeight = 0;
};

} // namespace engine::renderer
