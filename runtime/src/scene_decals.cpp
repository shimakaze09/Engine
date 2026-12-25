// Implements SceneDecals (scene_decals.h): the World's decals placed,
// coloured and ordered for the renderer's decal pass.

#include "scene_decals.h"

#include <algorithm>

#include "engine/math/transform.h"
#include "engine/renderer/material.h"
#include "engine/runtime/interpolated_transform.h"

namespace engine::runtime {

namespace {

/// `decal` placed by `model`, coloured by `material`; false when its box
/// has no finite inverse (a zero scale on the entity), which no pixel can
/// be projected into.
bool make_decal_draw(const DecalComponent &decal, const math::Mat4 &model,
                     const renderer::Material &material,
                     renderer::DecalDraw *out) noexcept {
  out->boxToWorld =
      math::mul(model, math::compose_trs(math::Vec3(0.0F, 0.0F, 0.0F),
                                         math::Quat(), decal.size));
  if (!math::inverse(out->boxToWorld, &out->worldToBox)) {
    return false;
  }
  out->color = math::Vec4(material.albedo.x, material.albedo.y,
                          material.albedo.z, material.opacity);
  out->texture = material.albedoTexture;
  out->layers = decal.layers;
  return true;
}

} // namespace

void SceneDecals::collect(const World &world,
                          const renderer::AssetDatabase *database,
                          float alpha) noexcept {
  m_list = renderer::DecalDrawList{};
  if (database == nullptr) {
    return;
  }
  std::uint32_t count = 0U;
  world.for_each<DecalComponent>([&](Entity entity,
                                     const DecalComponent &decal) noexcept {
    const WorldTransform *transform =
        world.get_world_transform_read_ptr(entity);
    const renderer::Material *material =
        (decal.materialAssetId != 0ULL)
            ? renderer::find_material_params(database, decal.materialAssetId)
            : nullptr;
    if ((transform == nullptr) || (material == nullptr) ||
        (count >= m_collected.size()) ||
        !make_decal_draw(
            decal, interpolated_world_matrix(world, entity, *transform, alpha),
            *material, &m_collected[count])) {
      return;
    }
    m_keys[count] = Key{decal.sortOrder, entity.index, count};
    ++count;
  });
  std::sort(m_keys.begin(), m_keys.begin() + count,
            [](const Key &a, const Key &b) noexcept {
              if (a.sortOrder != b.sortOrder) {
                return a.sortOrder < b.sortOrder;
              }
              return a.entityIndex < b.entityIndex;
            });
  for (std::uint32_t i = 0U; i < count; ++i) {
    m_sorted[i] = m_collected[m_keys[i].slot];
  }
  m_list.decals = m_sorted.data();
  m_list.count = count;
}

} // namespace engine::runtime
