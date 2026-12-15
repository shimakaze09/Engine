// Implements command buffer builder sorting and batching helpers.

#include "engine/renderer/command_buffer_builder.h"

#include <algorithm>
#include <cstddef>
#include <cstdint>
#include <cstring>

namespace engine::renderer {
namespace {

/// Compares vec3 values for exact equality.
bool vec3_equal(const math::Vec3 &lhs, const math::Vec3 &rhs) noexcept {
  return (lhs.x == rhs.x) && (lhs.y == rhs.y) && (lhs.z == rhs.z);
}

/// Orders vec3 values lexicographically for stable command sorting.
bool vec3_less(const math::Vec3 &lhs, const math::Vec3 &rhs) noexcept {
  if (lhs.x != rhs.x) {
    return lhs.x < rhs.x;
  }
  if (lhs.y != rhs.y) {
    return lhs.y < rhs.y;
  }
  return lhs.z < rhs.z;
}

/// Compares vec2 values exactly.
bool vec2_equal(const math::Vec2 &lhs, const math::Vec2 &rhs) noexcept {
  return (lhs.x == rhs.x) && (lhs.y == rhs.y);
}

/// Orders vec2 values lexicographically for stable command sorting.
bool vec2_less(const math::Vec2 &lhs, const math::Vec2 &rhs) noexcept {
  if (lhs.x != rhs.x) {
    return lhs.x < rhs.x;
  }
  return lhs.y < rhs.y;
}

/// Compares materials for static mesh instancing compatibility. A batch
/// uploads only its first command's material, so every field a pass
/// uploads or binds must agree.
bool materials_equal(const Material &lhs, const Material &rhs) noexcept {
  return vec3_equal(lhs.albedo, rhs.albedo) &&
         vec3_equal(lhs.emissive, rhs.emissive) &&
         (lhs.roughness == rhs.roughness) && (lhs.metallic == rhs.metallic) &&
         (lhs.opacity == rhs.opacity) && (lhs.alphaMode == rhs.alphaMode) &&
         (lhs.alphaCutoff == rhs.alphaCutoff) &&
         vec2_equal(lhs.uvTiling, rhs.uvTiling) &&
         vec2_equal(lhs.uvOffset, rhs.uvOffset) &&
         (lhs.albedoTexture == rhs.albedoTexture) &&
         (lhs.normalTexture == rhs.normalTexture) &&
         (lhs.metallicRoughnessTexture == rhs.metallicRoughnessTexture) &&
         (lhs.emissiveTexture == rhs.emissiveTexture) &&
         (lhs.occlusionTexture == rhs.occlusionTexture) &&
         (lhs.opacityTexture == rhs.opacityTexture) &&
         (lhs.textureUvSets == rhs.textureUvSets);
}

/// Orders materials for stable opaque command sorting.
bool material_less(const Material &lhs, const Material &rhs) noexcept {
  if (!vec3_equal(lhs.albedo, rhs.albedo)) {
    return vec3_less(lhs.albedo, rhs.albedo);
  }
  if (!vec3_equal(lhs.emissive, rhs.emissive)) {
    return vec3_less(lhs.emissive, rhs.emissive);
  }
  if (lhs.roughness != rhs.roughness) {
    return lhs.roughness < rhs.roughness;
  }
  if (lhs.metallic != rhs.metallic) {
    return lhs.metallic < rhs.metallic;
  }
  if (lhs.opacity != rhs.opacity) {
    return lhs.opacity < rhs.opacity;
  }
  if (lhs.albedoTexture.id != rhs.albedoTexture.id) {
    return lhs.albedoTexture.id < rhs.albedoTexture.id;
  }
  if (lhs.normalTexture.id != rhs.normalTexture.id) {
    return lhs.normalTexture.id < rhs.normalTexture.id;
  }
  // The remaining fields order after the legacy keys so materials that
  // differ only here still land adjacent and batch.
  if (lhs.alphaMode != rhs.alphaMode) {
    return lhs.alphaMode < rhs.alphaMode;
  }
  if (lhs.alphaCutoff != rhs.alphaCutoff) {
    return lhs.alphaCutoff < rhs.alphaCutoff;
  }
  if (!vec2_equal(lhs.uvTiling, rhs.uvTiling)) {
    return vec2_less(lhs.uvTiling, rhs.uvTiling);
  }
  if (!vec2_equal(lhs.uvOffset, rhs.uvOffset)) {
    return vec2_less(lhs.uvOffset, rhs.uvOffset);
  }
  if (lhs.metallicRoughnessTexture.id != rhs.metallicRoughnessTexture.id) {
    return lhs.metallicRoughnessTexture.id < rhs.metallicRoughnessTexture.id;
  }
  if (lhs.emissiveTexture.id != rhs.emissiveTexture.id) {
    return lhs.emissiveTexture.id < rhs.emissiveTexture.id;
  }
  if (lhs.occlusionTexture.id != rhs.occlusionTexture.id) {
    return lhs.occlusionTexture.id < rhs.occlusionTexture.id;
  }
  if (lhs.opacityTexture.id != rhs.opacityTexture.id) {
    return lhs.opacityTexture.id < rhs.opacityTexture.id;
  }
  return lhs.textureUvSets < rhs.textureUvSets;
}

/// Returns whether two adjacent draw commands can share one instance batch:
/// a batch uploads its first command's render layers and shadow receiving
/// too, which its lighting reads.
bool draw_commands_instance_compatible(const DrawCommand &lhs,
                                       const DrawCommand &rhs) noexcept {
  return (lhs.mesh == rhs.mesh) && (lhs.section == rhs.section) &&
         (lhs.layers == rhs.layers) &&
         (lhs.receiveShadows == rhs.receiveShadows) &&
         materials_equal(lhs.material, rhs.material) &&
         (lhs.foliageWindStrength == rhs.foliageWindStrength) &&
         (lhs.foliageWindFrequency == rhs.foliageWindFrequency);
}

/// Total order for commands the render keys cannot separate: the owning
/// entity, its mesh's section, then the model matrix bit for bit (a
/// foliage patch emits one command per instance under one entity). Without
/// it the sort's output for tie-equal draws would follow the input order,
/// which follows the thread each chunk ran on.
bool draw_identity_less(const DrawCommand &lhs,
                        const DrawCommand &rhs) noexcept {
  if (lhs.entity != rhs.entity) {
    return lhs.entity < rhs.entity;
  }
  if (lhs.section != rhs.section) {
    return lhs.section < rhs.section;
  }
  return std::memcmp(&lhs.modelMatrix, &rhs.modelMatrix,
                     sizeof(lhs.modelMatrix)) < 0;
}

} // namespace

/// Resets this object back to its reusable empty state.
void CommandBufferBuilder::reset() noexcept { m_commandCount = 0U; }

/// Submits work to the owning buffer or system.
bool CommandBufferBuilder::submit(const DrawCommand &command) noexcept {
  if (m_commandCount >= kMaxDrawCommands) {
    return false;
  }

  m_commands[m_commandCount] = command;
  ++m_commandCount;
  return true;
}

/// Appends all commands from another builder if capacity allows.
bool CommandBufferBuilder::append_from(
    const CommandBufferBuilder &other) noexcept {
  if (other.m_commandCount == 0U) {
    return true;
  }

  if ((m_commandCount + other.m_commandCount) > kMaxDrawCommands) {
    return false;
  }

  std::memcpy(m_commands.data() + m_commandCount, other.m_commands.data(),
              sizeof(DrawCommand) * other.m_commandCount);
  m_commandCount += other.m_commandCount;

  return true;
}

/// Sorts submitted commands by transparency, state, material, depth and
/// finally draw identity, so the order is total and input-independent.
void CommandBufferBuilder::sort_by_key() noexcept {
  std::sort(m_commands.begin(),
            m_commands.begin() + static_cast<std::ptrdiff_t>(m_commandCount),
            [](const DrawCommand &lhs, const DrawCommand &rhs) {
              const bool lhsTransparent = draw_key_is_transparent(lhs.sortKey);
              const bool rhsTransparent = draw_key_is_transparent(rhs.sortKey);
              if (lhsTransparent != rhsTransparent) {
                return lhsTransparent < rhsTransparent;
              }
              if (lhsTransparent) {
                const std::uint64_t lhsDepth = draw_key_depth(lhs.sortKey);
                const std::uint64_t rhsDepth = draw_key_depth(rhs.sortKey);
                if (lhsDepth != rhsDepth) {
                  return lhsDepth < rhsDepth;
                }
                if (lhs.sortKey.value != rhs.sortKey.value) {
                  return lhs.sortKey.value < rhs.sortKey.value;
                }
                return draw_identity_less(lhs, rhs);
              }

              const std::uint64_t lhsState = draw_key_state_bits(lhs.sortKey);
              const std::uint64_t rhsState = draw_key_state_bits(rhs.sortKey);
              if (lhsState != rhsState) {
                return lhsState < rhsState;
              }
              if (lhs.mesh.id != rhs.mesh.id) {
                return lhs.mesh.id < rhs.mesh.id;
              }
              if (!materials_equal(lhs.material, rhs.material)) {
                return material_less(lhs.material, rhs.material);
              }
              if (lhs.foliageWindStrength != rhs.foliageWindStrength) {
                return lhs.foliageWindStrength < rhs.foliageWindStrength;
              }
              if (lhs.foliageWindFrequency != rhs.foliageWindFrequency) {
                return lhs.foliageWindFrequency < rhs.foliageWindFrequency;
              }
              const std::uint64_t lhsDepth = draw_key_depth(lhs.sortKey);
              const std::uint64_t rhsDepth = draw_key_depth(rhs.sortKey);
              if (lhsDepth != rhsDepth) {
                return lhsDepth < rhsDepth;
              }
              return draw_identity_less(lhs, rhs);
            });
}

/// Returns the number of submitted commands.
std::size_t CommandBufferBuilder::command_count() const noexcept {
  return m_commandCount;
}

/// Returns a read-only view of the submitted command storage.
CommandBufferView CommandBufferBuilder::view() const noexcept {
  CommandBufferView commandBufferView{};
  commandBufferView.data = m_commands.data();
  commandBufferView.count = static_cast<std::uint32_t>(m_commandCount);
  return commandBufferView;
}

/// Builds the requested runtime data for static mesh batches.
std::size_t build_static_mesh_batches(CommandBufferView commandBufferView,
                                      std::size_t start, std::size_t end,
                                      StaticMeshBatch *batches,
                                      std::size_t batchCapacity) noexcept {
  if ((commandBufferView.data == nullptr) || (batches == nullptr) ||
      (batchCapacity == 0U)) {
    return 0U;
  }

  const std::size_t viewCount = static_cast<std::size_t>(commandBufferView.count);
  if (start > viewCount) {
    start = viewCount;
  }
  if (end > viewCount) {
    end = viewCount;
  }
  if (start >= end) {
    return 0U;
  }

  std::size_t batchCount = 0U;
  std::size_t first = start;
  while (first < end) {
    std::size_t next = first + 1U;
    while ((next < end) &&
           draw_commands_instance_compatible(commandBufferView.data[first],
                                             commandBufferView.data[next])) {
      ++next;
    }

    if (batchCount >= batchCapacity) {
      return batchCount;
    }

    batches[batchCount].first = static_cast<std::uint32_t>(first);
    batches[batchCount].count = static_cast<std::uint32_t>(next - first);
    ++batchCount;
    first = next;
  }

  return batchCount;
}

} // namespace engine::renderer
