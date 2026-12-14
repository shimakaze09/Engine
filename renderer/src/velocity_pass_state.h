// Declares the velocity pass's state: its programs and their parameters,
// and the target each render view keeps for its own velocity, both kept
// by the frame pass set, and the motion the pass hands the passes that
// read it. The pass itself is velocity_pass.h.

#pragma once

#include <cstdint>

#include "engine/math/mat4.h"
#include "engine/renderer/render_device.h"
#include "engine/renderer/shader_system.h"

namespace engine::renderer {

/// One velocity program and its parameters: the rigid one, or the skinned
/// one, which also takes a bone palette, each plain or MASKED, which also
/// takes an alpha mask's texture, cutoff and UV transform.
struct VelocityProgram final {
  ShaderProgramHandle shader{};
  DeviceProgramHandle program{};
  ShaderParam model{};
  ShaderParam view{};
  ShaderParam projection{};
  ShaderParam previousModel{};
  ShaderParam viewProjection{};
  ShaderParam previousViewProjection{};
  ShaderParam foliage{};
  ShaderParam time{};
  ShaderParam inverseProjection{};
  ShaderParam texel{};
  ShaderParam depthSampler{};
  ShaderParam bones{};
  ShaderParam mask{};
  ShaderParam alphaCutoff{};
  ShaderParam uvTiling{};
  ShaderParam uvOffset{};
};

/// The programs every view's pass shares. The pass is available while the
/// rigid program is; without the skinned one, a posed mesh is left to the
/// resolve's depth reprojection rather than drawn in its bind pose, and
/// without a MASKED one an alpha-mask surface is, rather than drawn whole
/// over what its cut-outs show.
struct VelocityPassResources final {
  bool available = false;
  VelocityProgram rigid{};
  VelocityProgram skinned{};
  VelocityProgram rigidMasked{};
  VelocityProgram skinnedMasked{};
  /// The palette the skinned program holds, so a run of one posed mesh
  /// uploads it once.
  std::uint32_t lastBonePalette = 0xFFFFFFFFU;
};

/// One view's velocity: an RGBA16F target at its drawable size, and the
/// camera its motion is measured from.
struct VelocityViewTarget final {
  DeviceTextureHandle texture{};
  RenderTargetHandle target{};
  int width = 0;
  int height = 0;
  /// The unjittered view-projection of the view's last flushed frame.
  math::Mat4 previousViewProjection{};
  /// That frame's time, in seconds, which the foliage sway was drawn at.
  float previousTime = 0.0F;
  bool hasPrevious = false;
  /// The size a creation last failed at, so a format the device cannot
  /// render is tried once per size rather than every frame.
  int failedWidth = 0;
  int failedHeight = 0;
};

/// What the velocity pass hands the passes that read motion, for one
/// view's frame.
struct ViewMotion final {
  /// The velocity target, or invalid when none was drawn: every pixel's
  /// motion is then the camera's alone.
  DeviceTextureHandle velocity{};
  /// From this frame's unjittered clip space to the previous frame's,
  /// which a pixel's depth reprojects through for the camera's motion;
  /// identity when the view has no previous frame.
  math::Mat4 reprojection{};
  /// Whether the view has a previous frame, so motion is measured at all.
  bool measured = false;
};

} // namespace engine::renderer
