// Declares the auto exposure pass's state: its three programs (the
// log-luminance reduction, the filter that averages it down a mip chain,
// and the adaptation that turns the average into an exposure) and their
// parameters, and what each render view keeps for it, both kept by the
// frame pass set. The pass itself is auto_exposure_pass.h.

#pragma once

#include "engine/renderer/render_device.h"
#include "engine/renderer/shader_system.h"

namespace engine::renderer {

/// The pass's programs, shared by every view. Each parameter is REQUIRED:
/// a dropped upload reads as 0 and breaks the average or the adaptation.
struct AutoExposurePassResources final {
  bool available = false;
  ShaderProgramHandle luminanceShader{};
  DeviceProgramHandle luminance{};
  ShaderParam luminanceScene{};
  ShaderProgramHandle downsampleShader{};
  DeviceProgramHandle downsample{};
  ShaderParam downsampleInput{};
  ShaderParam downsampleTexel{};
  ShaderProgramHandle adaptShader{};
  DeviceProgramHandle adapt{};
  ShaderParam adaptLuminance{};
  ShaderParam adaptPrevious{};
  ShaderParam adaptParams{};
};

/// How many levels the luminance chain has, the first at half the view's
/// drawable size and each next one half the last.
inline constexpr int kLuminanceMipLevels = 7;

/// One view's luminance chain, every level RGBA16F, with the drawable size
/// it was made for (kept after a failed creation too, so a size that
/// failed is not tried again every frame), and the two 1x1 exposure
/// targets the adaptation writes in turn.
struct AutoExposureViewTargets final {
  DeviceTextureHandle mips[kLuminanceMipLevels] = {};
  RenderTargetHandle mipTargets[kLuminanceMipLevels] = {};
  int widths[kLuminanceMipLevels] = {};
  int heights[kLuminanceMipLevels] = {};
  int allocatedWidth = 0;
  int allocatedHeight = 0;
  DeviceTextureHandle exposures[2] = {};
  RenderTargetHandle exposureTargets[2] = {};
  /// The target holding the latest exposure.
  int current = 0;
  /// Whether exposures[current] holds an adapted value. False once the
  /// targets are (re)created or the pass skips a frame, so the next
  /// adaptation starts from that frame's scene rather than a stale value.
  bool valid = false;
  /// When the view last adapted, in the flush's clock (seconds).
  float lastTimeSeconds = 0.0F;
};

} // namespace engine::renderer
