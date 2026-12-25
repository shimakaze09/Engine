// Declares how a pass draws one section of an uploaded mesh: its run of
// indices, or every vertex of a mesh without indices, once or instanced, a
// mirrored one the right way out. Every pass that draws a mesh goes through
// here, so a draw command has one place it turns into a device draw. A surface
// program also reads which optional vertex streams the mesh carries, uploaded
// from here.

#pragma once

#include "engine/renderer/command_buffer_builder.h"
#include "engine/renderer/mesh_loader.h"
#include "engine/renderer/render_device.h"

#include <cstdint>

namespace engine::renderer {

/// The parameter through which a surface program reads which optional
/// vertex streams the drawn mesh carries: uMeshStreams, whose x is
/// nonzero when it has colours and y when it has a second UV set. A
/// program reads a stream only when its flag is set, since a missing
/// stream's attribute reads other vertex data.
struct MeshStreamParams final {
  ShaderParam streams{};
};

/// Resolves `program`'s; a parameter the program lacks stays invalid,
/// and uploading through it does nothing. Inline, as the program loaders
/// that call it are built into test binaries that draw nothing. Render
/// thread.
inline MeshStreamParams
mesh_stream_params(const RenderDevice *dev,
                   DeviceProgramHandle program) noexcept {
  return MeshStreamParams{dev->shader_param(program, "uMeshStreams")};
}

/// Uploads which streams `mesh` carries through `params`, for the draws
/// of `mesh` that follow. Render thread.
inline void upload_mesh_streams(const RenderDevice *dev,
                                const MeshStreamParams &params,
                                const GpuMesh &mesh) noexcept {
  if (params.streams.valid()) {
    const float streams[2] = {mesh.hasColor ? 1.0F : 0.0F,
                              mesh.hasUV1 ? 1.0F : 0.0F};
    dev->set_param_vec2(params.streams, streams);
  }
}

/// Draws the section of `mesh` that `command` is of once, with the bound
/// program and state, and returns the triangles it drew. Render thread.
std::uint32_t draw_mesh_section(const RenderDevice *dev, const GpuMesh &mesh,
                                const DrawCommand &command) noexcept;

/// Draws the section of `mesh` that `command` is of, the first command of a
/// batch, `instances` times from its geometry's instance stream, and returns
/// the triangles drawn. An indexed mesh only: a mesh without indices draws
/// nothing and returns 0. Render thread.
std::uint64_t draw_mesh_section_instanced(const RenderDevice *dev,
                                          const GpuMesh &mesh,
                                          const DrawCommand &command,
                                          std::uint32_t instances) noexcept;

} // namespace engine::renderer
