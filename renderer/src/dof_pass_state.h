// Declares the depth-of-field pass's state: its three programs (the
// half-resolution prefilter that writes each texel's circle of
// confusion, the bokeh gather, and the full-resolution composite) and
// their parameters, owned by the renderer's backend state, and the
// targets each render view keeps for it. The pass itself is dof_pass.h.

#pragma once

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
  DeviceTextureHandle full{};
  RenderTargetHandle fullTarget{};
  int width = 0;
  int height = 0;
};

} // namespace engine::renderer
