// Declares the screen-space ambient occlusion pass's state: its occlusion
// and blur programs and their parameters, the hemisphere kernel it samples
// and the noise texture that turns it per pixel, kept by the frame pass
// set. The pass itself is ssao_pass.h; it draws into the occlusion and
// blur targets each view's pass resources hold.

#pragma once

#include "engine/renderer/render_device.h"
#include "engine/renderer/shader_system.h"

namespace engine::renderer {

/// How many hemisphere samples the occlusion program takes per pixel.
inline constexpr int kSsaoKernelSize = 32;

/// The pass's programs and sampling data, shared by every view. Every
/// parameter is REQUIRED: radius and bias upload from cvars each frame,
/// and a dropped upload reads as 0 and nulls the occlusion term. Of the
/// kernel array only its first element must be there, since a driver may
/// trim the active array.
struct SsaoPassResources final {
  bool available = false;
  ShaderProgramHandle shader{};
  DeviceProgramHandle program{};
  ShaderParam depth{};
  ShaderParam normal{};
  ShaderParam noise{};
  ShaderParam projection{};
  ShaderParam inverseProjection{};
  ShaderParam view{};
  ShaderParam noiseScale{};
  ShaderParam radius{};
  ShaderParam bias{};
  ShaderParam samples{};
  ShaderProgramHandle blurShader{};
  DeviceProgramHandle blurProgram{};
  ShaderParam blurInput{};
  ShaderParam blurTexel{};
  /// Sixteen rotation vectors, tiled across the screen.
  DeviceTextureHandle noiseTexture{};
  /// The hemisphere samples, xyz each.
  float kernel[kSsaoKernelSize * 3] = {};
};

} // namespace engine::renderer
