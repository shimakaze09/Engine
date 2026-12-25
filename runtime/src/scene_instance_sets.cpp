// Implements SceneInstanceSets (scene_instance_sets.h): the World's Mesh
// Scatters written as GPU instance sets, each rewritten only when its
// content hash changes.

#include "scene_instance_sets.h"

#include <cstring>
#include <new>

#include "engine/core/hash.h"
#include "engine/math/transform.h"
#include "engine/renderer/render_device.h"
#include "engine/runtime/interpolated_transform.h"
#include "engine/runtime/mesh_scatter.h"

namespace engine::runtime {

static_assert(kMaxMeshScatterInstances <= renderer::kMaxInstanceSetInstances,
              "every valid scatter fits one instance set");

namespace {

/// Floats one instance takes in a set: kInstanceElements vec4s.
constexpr std::uint32_t kInstanceFloats = renderer::kInstanceElements * 4U;

std::uint64_t append_bytes(std::uint64_t hash, const void *data,
                           std::size_t size) noexcept {
  const auto *bytes = static_cast<const std::uint8_t *>(data);
  for (std::size_t i = 0U; i < size; ++i) {
    hash = core::fnv1a_64_append(hash, bytes[i]);
  }
  return hash;
}

/// Hashes everything a set's instances follow from: the scatter's
/// placement settings and the matrix it is placed by.
std::uint64_t content_hash(const MeshScatterComponent &scatter,
                           const math::Mat4 &model) noexcept {
  std::uint64_t hash = core::kFnv1a64Offset;
  hash = append_bytes(hash, &scatter.count, sizeof(scatter.count));
  hash = append_bytes(hash, &scatter.size, sizeof(scatter.size));
  hash = append_bytes(hash, &scatter.seed, sizeof(scatter.seed));
  hash = append_bytes(hash, &scatter.minScale, sizeof(scatter.minScale));
  hash = append_bytes(hash, &scatter.maxScale, sizeof(scatter.maxScale));
  hash = append_bytes(hash, &scatter.randomYaw, sizeof(scatter.randomYaw));
  return append_bytes(hash, &model, sizeof(model));
}

/// The material the set draws with, when the G-buffer can draw it: the
/// scatter's, or the default one while it names none; false for one still
/// loading, or of another shading model or alpha mode.
bool set_material(const renderer::AssetDatabase *database,
                  const MeshScatterComponent &scatter,
                  renderer::Material *out) noexcept {
  if (scatter.materialAssetId != 0ULL) {
    const renderer::Material *material =
        renderer::find_material_params(database, scatter.materialAssetId);
    if (material == nullptr) {
      return false;
    }
    *out = *material;
  }
  return (out->shadingModel == renderer::ShadingModel::Pbr) &&
         (out->alphaMode == renderer::AlphaMode::Opaque);
}

/// The key a set is kept under: the entity's index and generation.
std::uint64_t set_key(Entity entity) noexcept {
  return (static_cast<std::uint64_t>(entity.generation) << 32U) | entity.index;
}

} // namespace

SceneInstanceSets::Slot *
SceneInstanceSets::slot_for(std::uint64_t key) noexcept {
  Slot *free = nullptr;
  for (Slot &slot : m_slots) {
    if (slot.used && (slot.key == key)) {
      return &slot;
    }
    if (!slot.used && (free == nullptr)) {
      free = &slot;
    }
  }
  if (free != nullptr) {
    free->used = true;
    free->key = key;
    free->contentHash = 0ULL;
  }
  return free;
}

bool SceneInstanceSets::write_set(Slot &slot,
                                  const MeshScatterComponent &scatter,
                                  const math::Mat4 &model,
                                  std::uint64_t contentHash) noexcept {
  if ((slot.contentHash == contentHash) && (slot.instances != nullptr)) {
    return true;
  }
  if (slot.capacity < scatter.count) {
    slot.instances.reset(
        new (std::nothrow) float[static_cast<std::size_t>(scatter.count) *
                                 kInstanceFloats]);
    slot.capacity = (slot.instances != nullptr) ? scatter.count : 0U;
    if (slot.instances == nullptr) {
      return false;
    }
  }
  float *out = slot.instances.get();
  for (std::uint32_t i = 0U; i < scatter.count; ++i) {
    const math::Mat4 matrix = math::mul(
        model, mesh_scatter_instance_matrix(mesh_scatter_instance(scatter, i)));
    float *instance = out + (static_cast<std::size_t>(i) * kInstanceFloats);
    std::memcpy(instance, &matrix.columns[0].x, sizeof(float) * 16U);
    std::memset(instance + 16U, 0, sizeof(float) * 4U);
  }
  slot.contentHash = contentHash;
  return true;
}

bool SceneInstanceSets::draws(Entity entity) const noexcept {
  const std::size_t word = entity.index / 64U;
  return (word < m_drawn.size()) &&
         ((m_drawn[word] >> (entity.index % 64U)) & 1ULL) != 0ULL;
}

void SceneInstanceSets::collect(const World &world,
                                renderer::AssetDatabase *database, float alpha,
                                bool enabled) noexcept {
  m_list = renderer::InstanceSetList{};
  m_drawn.fill(0ULL);
  for (Slot &slot : m_slots) {
    slot.named = false;
  }
  std::size_t count = 0U;
  if (enabled && (database != nullptr)) {
    world.for_each<MeshScatterComponent>(
        [&](Entity entity, const MeshScatterComponent &scatter) noexcept {
          const WorldTransform *transform =
              world.get_world_transform_read_ptr(entity);
          renderer::InstanceSetDraw set{};
          set.mesh =
              renderer::resolve_mesh_asset(database, scatter.meshAssetId);
          if ((transform == nullptr) || (scatter.count == 0U) ||
              (set.mesh == renderer::kInvalidMeshHandle) ||
              !set_material(database, scatter, &set.material) ||
              (count >= m_sets.size())) {
            return;
          }
          const math::Mat4 model =
              interpolated_world_matrix(world, entity, *transform, alpha);
          set.key = set_key(entity);
          Slot *slot = slot_for(set.key);
          set.contentHash = content_hash(scatter, model);
          if ((slot == nullptr) ||
              !write_set(*slot, scatter, model, set.contentHash)) {
            return;
          }
          slot->named = true;
          set.instances = slot->instances.get();
          set.count = scatter.count;
          set.layers = scatter.layers;
          set.castShadows = scatter.castShadows;
          set.receiveShadows = scatter.receiveShadows;
          set.mirrored = math::mirrors(model);
          m_sets[count++] = set;
          m_drawn[entity.index / 64U] |= 1ULL << (entity.index % 64U);
        });
  }
  // A scatter gone or no longer a set releases its instances.
  for (Slot &slot : m_slots) {
    if (slot.used && !slot.named) {
      slot = Slot{};
    }
  }
  m_list.sets = m_sets.data();
  m_list.count = count;
}

} // namespace engine::runtime
