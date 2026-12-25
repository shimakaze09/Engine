// Implements DrawKindScan (draw_kind_scan.h): the round through a World's
// entities and what each of their drawing components gives.

#include "draw_kind_scan.h"

#include <algorithm>

#include "draw_materials.h"
#include "engine/math/transform.h"

namespace engine::runtime {

namespace {

/// The loaded mesh of asset `id`, and its handle in *outHandle; null while
/// it is not loaded. Looking does not count as using the mesh.
const renderer::GpuMesh *loaded_mesh(const DrawKindSources &sources,
                                     content::AssetId id,
                                     renderer::MeshHandle *outHandle) noexcept {
  *outHandle = renderer::peek_mesh_asset(sources.database, id);
  return (*outHandle != renderer::kInvalidMeshHandle)
             ? renderer::lookup_gpu_mesh(sources.meshes, *outHandle)
             : nullptr;
}

} // namespace

void DrawKindScan::look(const DrawKindSources &sources,
                        std::size_t entities) noexcept {
  const World &world = *sources.world;
  if (world.content_epoch() != m_contentEpoch) {
    m_contentEpoch = world.content_epoch();
    start_over();
  }
  const std::size_t total = world.world_transform_count();
  for (std::size_t left = std::min(entities, total); left > 0U;) {
    m_next = (m_next < total) ? m_next : 0U;
    const std::size_t count = std::min(left, total - m_next);
    const Entity *found = nullptr;
    const WorldTransform *transforms = nullptr;
    if (!world.read_world_transform_range(m_next, count, &found, &transforms)) {
      return;
    }
    for (std::size_t i = 0U; i < count; ++i) {
      const std::size_t before = m_sampleCount;
      const bool fits = look_at(sources, found[i], transforms[i]);
      m_nothingNew = (m_sampleCount == before) ? (m_nothingNew + 1U) : 0U;
      if (!fits) {
        m_nothingNew = 0U;
        m_complete = false;
        return;
      }
      ++m_next;
    }
    left -= count;
  }
  m_complete = m_nothingNew >= total;
}

void DrawKindScan::take(std::size_t count) noexcept {
  const std::size_t taken = std::min(count, m_sampleCount);
  if (taken == 0U) {
    return;
  }
  std::copy(m_samples.begin() + static_cast<std::ptrdiff_t>(taken),
            m_samples.begin() + static_cast<std::ptrdiff_t>(m_sampleCount),
            m_samples.begin());
  m_sampleCount -= taken;
}

void DrawKindScan::forget_all() noexcept {
  start_over();
  m_known.reset();
}

void DrawKindScan::start_over() noexcept {
  for (const DrawKindSample &sample : samples()) {
    forget(sample.kind);
  }
  m_sampleCount = 0U;
  m_next = 0U;
  m_nothingNew = 0U;
  m_complete = false;
}

bool DrawKindScan::look_at(const DrawKindSources &sources, Entity entity,
                           const WorldTransform &transform) noexcept {
  const World &world = *sources.world;
  // The instances of a scatter and of a foliage patch scale by positive
  // factors, so the entity's own matrix decides for them all.
  const bool mirrored = math::mirrors(transform.matrix);
  const MeshComponent *mesh = world.get_mesh_component_ptr(entity);
  if ((mesh != nullptr) && !look_at_mesh(sources, entity, *mesh, mirrored)) {
    return false;
  }
  const MeshScatterComponent *scatter = world.get_mesh_scatter_ptr(entity);
  if ((scatter != nullptr) &&
      !look_at_asset(sources, scatter->meshAssetId,
                     scatter_material(sources.database, *scatter),
                     {.overlay = (scatter->layers & sources.overlayMask) != 0U,
                      .mirrored = mirrored})) {
    return false;
  }
  const FoliagePatchComponent *foliage =
      world.get_foliage_patch_component_ptr(entity);
  return (foliage == nullptr) || look_at_foliage(sources, *foliage, mirrored);
}

// A character is drawn in its bind pose until the first step of its
// animation, so a posed mesh gives both kinds.
bool DrawKindScan::look_at_mesh(const DrawKindSources &sources, Entity entity,
                                const MeshComponent &component,
                                bool mirrored) noexcept {
  const World &world = *sources.world;
  DrawKindSample sample{};
  const renderer::GpuMesh *mesh =
      loaded_mesh(sources, component.meshAssetId, &sample.mesh);
  if (mesh == nullptr) {
    return true;
  }
  const renderer::Material base =
      draw_material(world, sources.database, component);
  const MaterialSlotsComponent *slots = world.get_material_slots_ptr(entity);
  const bool posed =
      mesh->hasSkin && (world.get_animation_component_ptr(entity) != nullptr);
  sample.use.overlay = (component.layers & sources.overlayMask) != 0U;
  sample.use.mirrored = mirrored;
  const std::uint32_t sections = std::max(mesh->sectionCount, 1U);
  for (std::uint32_t section = 0U; section < sections; ++section) {
    sample.section = static_cast<std::uint8_t>(section);
    sample.material = slot_material(
        sources.database, slots,
        renderer::mesh_section(*mesh, section).materialSlot, base);
    sample.use.posed = false;
    if (!add(sample, *mesh)) {
      return false;
    }
    sample.use.posed = true;
    if (posed && !add(sample, *mesh)) {
      return false;
    }
  }
  return true;
}

bool DrawKindScan::look_at_foliage(const DrawKindSources &sources,
                                   const FoliagePatchComponent &foliage,
                                   bool mirrored) noexcept {
  const renderer::Material material = foliage_material(foliage);
  // Foliage is on the default render layer.
  const DrawUse use{.overlay =
                        (math::kRenderLayerDefault & sources.overlayMask) != 0U,
                    .mirrored = mirrored};
  for (const content::AssetId id : foliage.meshAssetIds) {
    if (!look_at_asset(sources, id, material, use)) {
      return false;
    }
  }
  return true;
}

// Every section of such a mesh draws in the one material, so the first
// stands for them all.
bool DrawKindScan::look_at_asset(const DrawKindSources &sources,
                                 content::AssetId id,
                                 const renderer::Material &material,
                                 DrawUse use) noexcept {
  DrawKindSample sample{};
  const renderer::GpuMesh *mesh = loaded_mesh(sources, id, &sample.mesh);
  sample.material = material;
  sample.use = use;
  return (mesh == nullptr) || add(sample, *mesh);
}

bool DrawKindScan::add(DrawKindSample sample,
                       const renderer::GpuMesh &mesh) noexcept {
  sample.kind = draw_kind(sample.material, mesh, sample.use);
  if (m_known[sample.kind]) {
    return true;
  }
  if (m_sampleCount >= m_samples.size()) {
    return false;
  }
  m_known[sample.kind] = true;
  m_samples[m_sampleCount] = sample;
  ++m_sampleCount;
  return true;
}

} // namespace engine::runtime
