// Declares the temporal anti-aliasing pass's state: the resolve program
// and its parameters, and the history each render view keeps of its own
// previous resolves, both kept by the frame pass set. The pass itself is
// taa_pass.h.

#pragma once

#include <cstdint>

#include "engine/math/mat4.h"
#include "engine/renderer/render_device.h"
#include "engine/renderer/shader_system.h"

namespace engine::renderer {

/// The resolve program and its parameters, shared by every view.
struct TaaPassResources final {
  bool available = false;
  ShaderProgramHandle shader{};
  DeviceProgramHandle program{};
  ShaderParam currentSampler{};
  ShaderParam historySampler{};
  ShaderParam depthSampler{};
  ShaderParam velocitySampler{};
  ShaderParam params{};
  ShaderParam texel{};
  ShaderParam reproject{};
};

/// One view's resolves: two RGBA16F targets at its drawable size, one
/// holding the last resolve while the next is written into the other.
struct TaaViewHistory final {
  DeviceTextureHandle textures[2] = {};
  RenderTargetHandle targets[2] = {};
  int width = 0;
  int height = 0;
  /// The target holding the last resolve.
  int current = 0;
  /// Whether textures[current] holds a resolve of the frame before: false
  /// once the targets are (re)created or the pass skips a frame, so the
  /// next resolve starts from its own frame alone.
  bool valid = false;
  /// The last resolved frame's unjittered view-projection, which this
  /// frame's pixels reproject into.
  math::Mat4 previousViewProjection{};
  /// Position in the jitter sequence of the frame being drawn.
  std::uint32_t frame = 0U;
  /// The view's frame (RenderViewResources::renderedFrames) the last
  /// resolve drew; a resolve that does not follow it directly starts
  /// afresh, since the pass skipped the frames between.
  std::uint64_t resolvedFrame = 0U;
};

} // namespace engine::renderer
