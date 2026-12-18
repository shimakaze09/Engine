// Declares a view's depth pyramid: two compute programs reduce its scene
// depth into a mip chain of the farthest depth under each texel
// (depth_pyramid_seed.cs.sc, then depth_pyramid_reduce.cs.sc for each
// level), which instance culling tests boxes against
// (instance_occlusion.sh): the hierarchical-Z occlusion of Unreal's HZB
// and Nanite. The instance-set pass builds it after the first phase of
// the camera's sets is drawn (instance_set_reveal.h) and keeps it for the
// next frame's first phase; it keeps the view-projection it was drawn
// with and the frame it was built on, so a cull reprojects through that
// camera and never reads a pyramid older than one frame.

#pragma once

#include "instance_cull.h"

#include "engine/math/mat4.h"
#include "engine/renderer/render_device.h"
#include "engine/renderer/shader_system.h"

#include <cstdint>

namespace engine::renderer {

struct FrameFlushContext;

/// The seed and reduce programs and their parameters, every one REQUIRED.
struct DepthPyramidProgram final {
  bool available = false;
  ShaderProgramHandle seedShader{};
  ShaderProgramHandle reduceShader{};
  DeviceProgramHandle seed{};
  DeviceProgramHandle reduce{};
  ShaderParam seedDepth{};
  ShaderParam seedSize{};
  ShaderParam reduceSize{};
};

/// Loads the programs. Soft-fail: without compute, or with a program or
/// parameter missing, they are unavailable, logs why and returns false,
/// and instance sets cull by frustum only. Cold, render thread.
bool init_depth_pyramid_program(DepthPyramidProgram &program,
                                const RenderDevice *dev) noexcept;

/// Re-reads the programs and their parameters after a shader reload;
/// false, with them unavailable, when one is gone.
bool resolve_depth_pyramid_program(DepthPyramidProgram &program,
                                   const RenderDevice *dev) noexcept;

/// Destroys the programs; each view's pyramid goes with
/// release_depth_pyramid_view.
void release_depth_pyramid_program(DepthPyramidProgram &program,
                                   const RenderDevice *dev) noexcept;

/// A side of a depth's pyramid's level 0: the side rounded down to a power
/// of two, so every level after halves exactly, as the device's mip chain
/// does; 0 for an empty side. Pure.
std::int32_t depth_pyramid_base(std::int32_t side) noexcept;

/// The levels of the pyramid of a `width` x `height` depth, from level 0
/// down to 1 x 1; 0 for an empty depth. Pure.
std::int32_t depth_pyramid_levels(std::int32_t width,
                                  std::int32_t height) noexcept;

/// A pyramid texture (R32F, storage, every level), its level 0 size, and
/// the depth size it was made for.
struct DepthPyramid final {
  DeviceTextureHandle texture{};
  std::int32_t width = 0;
  std::int32_t height = 0;
  std::int32_t depthWidth = 0;
  std::int32_t depthHeight = 0;
  std::int32_t levels = 0;
};

/// Makes `pyramid` fit a `width` x `height` depth, recreating its texture
/// when the size changed. False, with the pyramid released, when the
/// device refuses the texture or the size is empty. Render thread;
/// allocates a device texture only when the size changes.
bool ensure_depth_pyramid(DepthPyramid &pyramid, const RenderDevice *dev,
                          std::int32_t width, std::int32_t height) noexcept;

/// Destroys the pyramid's texture and empties it.
void release_depth_pyramid(DepthPyramid &pyramid,
                           const RenderDevice *dev) noexcept;

/// Records the dispatches reducing `depth`, a depth texture of the
/// pyramid's depth size, into every level of `pyramid`, outside any
/// target. False, recording nothing, while the programs are unavailable or
/// the pyramid is empty. Render thread; allocates nothing.
bool record_depth_pyramid(const RenderDevice *dev,
                          const DepthPyramidProgram &program,
                          const DepthPyramid &pyramid,
                          DeviceTextureHandle depth) noexcept;

/// One view's pyramid, the view-projection its depth was drawn with, and
/// the view's frame (RenderViewResources::renderedFrames) it was built on.
struct DepthPyramidView final {
  DepthPyramid pyramid{};
  math::Mat4 viewProjection{};
  std::uint64_t builtFrame = 0U;
  bool built = false;
};

/// Releases the view's pyramid.
void release_depth_pyramid_view(DepthPyramidView &view,
                                const RenderDevice *dev) noexcept;

/// Reduces the view's current scene depth into its pyramid, outside any
/// target, and records the frame and the unjittered view-projection it
/// was drawn with; false, the view keeping no pyramid, when it cannot be
/// made. Render thread; allocates a device texture only when the view's
/// size changes.
bool build_depth_pyramid(FrameFlushContext &ctx,
                         const DepthPyramidProgram &program,
                         DepthPyramidView &view) noexcept;

/// The occlusion a cull tests against `view`'s pyramid, for `dev`'s
/// conventions, setting what it hides aside in `occludedView`; false when
/// the pyramid was not built on the view's frame `frame`, so no stale
/// depth culls. Pure.
bool depth_pyramid_occlusion(const DepthPyramidView &view, std::uint64_t frame,
                             const RenderDevice &dev,
                             std::uint32_t occludedView,
                             InstanceOcclusion *out) noexcept;

} // namespace engine::renderer
