// Declares the bloom pass's state: its three programs (the bright pass
// that keeps what is over the threshold, and the filters that take it down
// a mip chain and back up) and their parameters, and the chain each render
// view keeps for it, both kept by the frame pass set. The pass itself is
// bloom_pass.h.

#pragma once

#include "engine/renderer/render_device.h"
#include "engine/renderer/shader_system.h"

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

/// How many levels the chain has, the first at half the view's drawable
/// size and each next one half the last.
inline constexpr int kBloomMipLevels = 6;

/// One view's bloom chain, every level RGBA16F, and the drawable size it
/// was made for, kept after a failed creation too, so a size that failed
/// is not tried again every frame.
struct BloomViewTargets final {
  DeviceTextureHandle textures[kBloomMipLevels] = {};
  RenderTargetHandle targets[kBloomMipLevels] = {};
  int widths[kBloomMipLevels] = {};
  int heights[kBloomMipLevels] = {};
  int allocatedWidth = 0;
  int allocatedHeight = 0;
};

} // namespace engine::renderer
