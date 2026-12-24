// Implements the material and mesh choices declared in draw_materials.h.

#include "draw_materials.h"

#include <cstddef>

#include "engine/renderer/scene_capture.h"

namespace engine::runtime {

renderer::Material draw_material(const World &world,
                                 const renderer::AssetDatabase *database,
                                 const MeshComponent &mesh) noexcept {
  renderer::Material material{};
  const renderer::Material *referenced =
      (mesh.materialAssetId != 0ULL)
          ? renderer::find_material_params(database, mesh.materialAssetId)
          : nullptr;
  if (referenced != nullptr) {
    material = *referenced;
  } else {
    material.albedo = mesh.albedo;
    material.roughness = mesh.roughness;
    material.metallic = mesh.metallic;
    material.opacity = mesh.opacity;
  }
  // The capture handle is a stable read-only registration, so this is safe
  // from worker threads.
  if (mesh.sceneCaptureSourceId != 0U) {
    const Entity captureEntity =
        world.find_entity_by_persistent_id(mesh.sceneCaptureSourceId);
    const std::int32_t captureSlot =
        world.scene_capture_slot_for_entity(captureEntity);
    const renderer::TextureHandle captureTexture =
        (captureSlot >= 0) ? renderer::scene_capture_texture_handle(
                                 static_cast<std::size_t>(captureSlot))
                           : renderer::kInvalidTextureHandle;
    if (captureTexture != renderer::kInvalidTextureHandle) {
      material.albedoTexture = captureTexture;
    }
  }
  return material;
}

renderer::Material slot_material(const renderer::AssetDatabase *database,
                                 const MaterialSlotsComponent *slots,
                                 std::uint32_t slot,
                                 const renderer::Material &base) noexcept {
  if ((slots == nullptr) || (slot == 0U) ||
      (slot > MaterialSlotsComponent::kSlots)) {
    return base;
  }
  const std::uint64_t id = slots->materialAssetIds[slot - 1U];
  const renderer::Material *material =
      (id != 0ULL) ? renderer::find_material_params(database, id) : nullptr;
  return (material != nullptr) ? *material : base;
}

renderer::Material
scatter_material(const renderer::AssetDatabase *database,
                 const MeshScatterComponent &scatter) noexcept {
  const renderer::Material *referenced =
      (scatter.materialAssetId != 0ULL)
          ? renderer::find_material_params(database, scatter.materialAssetId)
          : nullptr;
  return (referenced != nullptr) ? *referenced : renderer::Material{};
}

renderer::Material
foliage_material(const FoliagePatchComponent &foliage) noexcept {
  renderer::Material material{};
  material.albedo = foliage.albedo;
  material.roughness = foliage.roughness;
  material.metallic = foliage.metallic;
  material.opacity = foliage.opacity;
  return material;
}

content::AssetId foliage_mesh_asset(const FoliagePatchComponent &foliage,
                                    std::uint32_t lod) noexcept {
  if (lod < static_cast<std::uint32_t>(FoliagePatchComponent::kMaxLods)) {
    const content::AssetId selected = foliage.meshAssetIds[lod];
    if (selected != content::kInvalidAssetId) {
      return selected;
    }
  }
  for (std::size_t i = 0U; i < FoliagePatchComponent::kMaxLods; ++i) {
    if (foliage.meshAssetIds[i] != content::kInvalidAssetId) {
      return foliage.meshAssetIds[i];
    }
  }
  return content::kInvalidAssetId;
}

} // namespace engine::runtime
