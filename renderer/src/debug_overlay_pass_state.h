// Declares the debug overlay pass's state: its line program, the streamed
// vertex buffer it draws through and the scratch it gathers the frame's
// primitives in, kept by the frame pass set. The pass itself is
// debug_overlay_pass.h.

#pragma once

#include "engine/core/debug_draw.h"
#include "engine/renderer/render_device.h"
#include "engine/renderer/shader_system.h"

#include <cstddef>

namespace engine::renderer {

/// Lines one frame's overlay gathers; past them the rest go undrawn.
inline constexpr std::size_t kMaxDebugLineDraws = 1024U;
/// Spheres one frame's overlay gathers; past them the rest go undrawn.
inline constexpr std::size_t kMaxDebugSphereDraws = 512U;
/// Segments one upload and draw carries; more draw in further chunks.
inline constexpr std::size_t kDebugSegmentChunk = 1024U;
/// Two vertices of seven floats each: position and colour.
inline constexpr std::size_t kDebugFloatsPerSegment = 14U;

/// The pass's program, geometry and scratch, shared by every view. The
/// view-projection parameter is REQUIRED: lines cannot project without
/// it. Unavailable, the pass draws nothing but still ages the frame's
/// primitives.
struct DebugOverlayPassResources final {
  bool available = false;
  ShaderProgramHandle shader{};
  DeviceProgramHandle program{};
  ShaderParam viewProjection{};
  /// Streamed position and colour vertices, and the geometry over them.
  DeviceBufferHandle vertices{};
  DeviceGeometryHandle geometry{};
  /// kMaxDebugLineDraws lines, kMaxDebugSphereDraws spheres and one
  /// chunk's vertices (allocate_debug_overlay_scratch).
  core::DebugLine *lines = nullptr;
  core::DebugSphere *spheres = nullptr;
  float *chunk = nullptr;
  /// Text primitives are gathered but not drawn; the first frame that
  /// holds one says so, once.
  bool textReported = false;
};

} // namespace engine::renderer
