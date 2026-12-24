// A World and the tables its components' assets live in, for the suites of
// the pipeline warm-up: meshes and materials are registered by path without
// a device, and entities that draw with them added.

#pragma once

#include "draw_kind_scan.h"
#include "engine/content/asset_metadata.h"
#include "engine/renderer/asset_database.h"
#include "engine/renderer/material.h"
#include "engine/renderer/mesh_loader.h"
#include "engine/runtime/world.h"

#include <cstdint>
#include <memory>
#include <new>
#include <string>
#include <vector>

namespace engine::tests {

/// The render layer the stage's camera overlays.
inline constexpr std::uint32_t kStageOverlayLayer = 0x8U;

/// An indexed mesh a metre across with no more streams than every mesh has.
inline renderer::GpuMesh plain_mesh() noexcept {
  renderer::GpuMesh mesh{};
  mesh.vertexCount = 24U;
  mesh.indexCount = 36U;
  mesh.boundsHalfExtents = math::Vec3(0.5F, 0.5F, 0.5F);
  return mesh;
}

/// plain_mesh with the vertex streams of `variant`, below 8: each has others
/// and so makes draws of another kind.
inline renderer::GpuMesh mesh_variant(unsigned int variant) noexcept {
  renderer::GpuMesh mesh = plain_mesh();
  mesh.hasUV1 = (variant & 1U) != 0U;
  mesh.hasColor = (variant & 2U) != 0U;
  mesh.hasSkin = (variant & 4U) != 0U;
  return mesh;
}

/// The stage; `ready` first, which is false without the memory for it.
struct DrawKindStage final {
  std::unique_ptr<runtime::World> world{new (std::nothrow) runtime::World()};
  std::unique_ptr<renderer::AssetDatabase> database{
      new (std::nothrow) renderer::AssetDatabase()};
  std::unique_ptr<renderer::GpuMeshRegistry> meshes{
      new (std::nothrow) renderer::GpuMeshRegistry()};

  bool ready() const noexcept {
    if ((world == nullptr) || (database == nullptr) || (meshes == nullptr)) {
      return false;
    }
    renderer::clear_asset_database(database.get());
    return true;
  }

  runtime::DrawKindSources sources() const noexcept {
    return {world.get(), database.get(), meshes.get(), kStageOverlayLayer};
  }

  /// Registers `mesh` as loaded under `path`; kInvalidAssetId on failure.
  content::AssetId add_mesh(const std::string &path,
                            const renderer::GpuMesh &mesh) const {
    const renderer::MeshHandle handle =
        renderer::register_gpu_mesh(meshes.get(), mesh);
    const content::AssetId id = content::make_asset_id_from_path(path.c_str());
    return renderer::register_mesh_asset(database.get(), id, path.c_str(),
                                         handle)
               ? id
               : content::kInvalidAssetId;
  }

  content::AssetId add_material(const char *path,
                                const renderer::Material &material) const {
    const content::AssetId id = content::make_asset_id_from_path(path);
    return renderer::register_material_asset(database.get(), id, path, material)
               ? id
               : content::kInvalidAssetId;
  }

  /// `count` meshes, at most eight, of as many kinds.
  std::vector<content::AssetId> add_variants(unsigned int count) const {
    std::vector<content::AssetId> ids;
    for (unsigned int i = 0U; i < count; ++i) {
      ids.push_back(
          add_mesh("unit://variant_" + std::to_string(i), mesh_variant(i)));
    }
    return ids;
  }

  /// An entity drawing `mesh` in its own colour, on `layers`;
  /// kInvalidEntity on failure.
  runtime::Entity
  add_object(content::AssetId mesh,
             std::uint32_t layers = math::kRenderLayerDefault) const {
    const runtime::Entity entity = world->create_scene_object();
    runtime::MeshComponent component{};
    component.meshAssetId = mesh;
    component.layers = layers;
    return world->add_mesh_component(entity, component)
               ? entity
               : runtime::kInvalidEntity;
  }
};

} // namespace engine::tests
