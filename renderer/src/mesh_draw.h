// Declares how a pass draws one section of an uploaded mesh: its run of
// indices, or every vertex of a mesh without indices, once or instanced.
// Every pass that draws a mesh goes through here, so a section's range
// has one place it turns into a device draw.

#pragma once

#include "engine/renderer/mesh_loader.h"
#include "engine/renderer/render_device.h"

#include <cstdint>

namespace engine::renderer {

/// Draws section `section` of `mesh` once with the bound program and
/// state, and returns the triangles it drew. Render thread.
std::uint32_t draw_mesh_section(const RenderDevice *dev, const GpuMesh &mesh,
                                std::uint32_t section) noexcept;

/// Draws section `section` of `mesh` `instances` times from its geometry's
/// instance stream, and returns the triangles drawn. An indexed mesh only:
/// a mesh without indices draws nothing and returns 0. Render thread.
std::uint64_t draw_mesh_section_instanced(const RenderDevice *dev,
                                          const GpuMesh &mesh,
                                          std::uint32_t section,
                                          std::uint32_t instances) noexcept;

} // namespace engine::renderer
