// Declares the depth-of-field pass's state: its three programs (the
// half-resolution prefilter that writes each texel's circle of
// confusion, the bokeh gather, and the full-resolution composite) and
// their parameters, and the targets each render view keeps for it, both
// kept by the frame pass set. The pass itself is dof_pass.h.

#pragma once

#include "engine/renderer/frame_resource_lifetime.h"
#include "engine/renderer/render_device.h"
#include "engine/renderer/shader_system.h"

namespace engine::renderer {

/// One of the pass's fullscreen programs.
struct DofProgram final {
  ShaderProgramHandle shader{};
  DeviceProgramHandle program{};
  ShaderParam source{};
  ShaderParam depth{};
  ShaderParam bokeh{};
  ShaderParam lens{};
  ShaderParam texel{};
  ShaderParam inverseProjection{};
};

/// The pass's programs, shared by every view.
struct DofPassResources final {
  bool available = false;
  DofProgram prefilter{};
  DofProgram bokeh{};
  DofProgram composite{};
};

/// One view's depth-of-field targets: the prefiltered colour and its
/// circles of confusion and the gathered bokeh at half its drawable size,
/// and the composite at full size, all RGBA16F.
struct DofViewTargets final {
  DeviceTextureHandle half[2] = {};
  RenderTargetHandle halfTargets[2] = {};
  /// A view texture (view_textures.h), held for the post input's
  /// lifetime in `view`, so it can share the G-buffer's.
  DeviceTextureHandle full{};
  RenderTargetHandle fullTarget{};
  std::size_t view = 0U;
  FrameResourceLifetime fullLifetime{};
  int width = 0;
  int height = 0;
};

} // namespace engine::renderer
