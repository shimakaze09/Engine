// Implements a mesh section's draw (mesh_draw.h).

#include "mesh_draw.h"

#include "front_face.h"

namespace engine::renderer {

std::uint32_t draw_mesh_section(const RenderDevice *dev, const GpuMesh &mesh,
                                const DrawCommand &command) noexcept {
  const FrontFaceScope frontFace(dev, command.mirrored);
  if (mesh.indexCount == 0U) {
    dev->draw(mesh.geometry, PrimitiveTopology::Triangles, 0,
              static_cast<std::int32_t>(mesh.vertexCount));
    return mesh.vertexCount / 3U;
  }
  const core::MeshAssetSection run = mesh_section(mesh, command.section);
  dev->draw_indexed(mesh.geometry, static_cast<std::int32_t>(run.firstIndex),
                    static_cast<std::int32_t>(run.indexCount));
  return run.indexCount / 3U;
}

std::uint64_t draw_mesh_section_instanced(const RenderDevice *dev,
                                          const GpuMesh &mesh,
                                          const DrawCommand &command,
                                          std::uint32_t instances) noexcept {
  if (mesh.indexCount == 0U) {
    return 0U;
  }
  const FrontFaceScope frontFace(dev, command.mirrored);
  const core::MeshAssetSection run = mesh_section(mesh, command.section);
  dev->draw_indexed_instanced(mesh.geometry,
                              static_cast<std::int32_t>(run.firstIndex),
                              static_cast<std::int32_t>(run.indexCount),
                              static_cast<std::int32_t>(instances));
  return (run.indexCount / 3U) * static_cast<std::uint64_t>(instances);
}

} // namespace engine::renderer
