// Declares the motion blur pass's state: its three programs (the tile
// pass that keeps each tile's longest smear, the neighbourhood pass, and
// the full-resolution gather) and their parameters, and the targets each
// render view keeps for it, both kept by the frame pass set. The pass
// itself is motion_blur_pass.h.

#pragma once

#include "engine/renderer/frame_resource_lifetime.h"
#include "engine/renderer/render_device.h"
#include "engine/renderer/shader_system.h"

namespace engine::renderer {

/// One of the pass's fullscreen programs. Each stage reads only some of
/// the parameters; the rest stay invalid.
struct MotionBlurProgram final {
  ShaderProgramHandle shader{};
  DeviceProgramHandle program{};
  ShaderParam color{};
  ShaderParam depth{};
  ShaderParam velocity{};
  ShaderParam tiles{};
  ShaderParam neighbor{};
  ShaderParam reproject{};
  ShaderParam params{};
  ShaderParam texel{};
  ShaderParam tileTexel{};
  ShaderParam inverseProjection{};
};

/// The pass's programs, shared by every view.
struct MotionBlurPassResources final {
  bool available = false;
  MotionBlurProgram tiles{};
  MotionBlurProgram neighbor{};
  MotionBlurProgram gather{};
};

/// One view's motion blur targets, all RGBA16F: the tiles' longest smears
/// and their neighbourhoods' at one texel per tile, and the blurred image
/// at the view's drawable size.
struct MotionBlurViewTargets final {
  DeviceTextureHandle tiles{};
  RenderTargetHandle tilesTarget{};
  DeviceTextureHandle neighbor{};
  RenderTargetHandle neighborTarget{};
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
