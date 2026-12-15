// Declares SceneInstanceSets, which turns the World's Mesh Scatters into
// the GPU instance sets both render views draw while the renderer draws
// sets (renderer_draws_instance_sets): each scatter's instances written
// once into a buffer of world-space matrices and rewritten only when the
// scatter or its placement changes, so a still scatter costs the CPU
// nothing per frame whatever its count.

#pragma once

#include <array>
#include <cstddef>
#include <cstdint>
#include <memory>

#include "engine/renderer/asset_database.h"
#include "engine/renderer/instance_set.h"
#include "engine/runtime/world.h"

namespace engine::runtime {

/// The frame's instance sets and the buffers they are written into.
class SceneInstanceSets final {
public:
  /// Rebuilds the list from `world` when `enabled`, else empties it.
  /// Takes each scatter whose mesh is loaded and whose material (the
  /// default one while it names none) is physically based and opaque,
  /// which the G-buffer draws; any other stays with render prep. A set is
  /// placed at `alpha` of the way from its entity's previous fixed-step
  /// pose to its current one, as its commands would be. Writing a
  /// changed set allocates its buffer when it grows past what it held,
  /// and a set whose buffer cannot be allocated stays with render prep.
  /// Main thread, before render prep's jobs start.
  void collect(const World &world, renderer::AssetDatabase *database,
               float alpha, bool enabled) noexcept;

  /// The list collect last built; its storage is this object's, and stays
  /// valid until the next collect.
  const renderer::InstanceSetList &draw_list() const noexcept { return m_list; }

  /// Whether `entity`'s scatter is in the list, so render prep leaves its
  /// camera draws to the set. Safe from render prep's jobs: it only reads
  /// what collect wrote before they started.
  bool draws(Entity entity) const noexcept;

private:
  /// One scatter's written instances, kept across frames under its key.
  struct Slot final {
    std::uint64_t key = 0ULL;
    std::uint64_t contentHash = 0ULL;
    std::unique_ptr<float[]> instances{};
    std::uint32_t capacity = 0U;
    bool used = false;
    bool named = false;
  };

  Slot *slot_for(std::uint64_t key) noexcept;
  bool write_set(Slot &slot, const MeshScatterComponent &scatter,
                 const math::Mat4 &model, std::uint64_t contentHash) noexcept;

  static constexpr std::size_t kSetCapacity = World::kMaxMeshScatterComponents;
  static constexpr std::size_t kEntityWords = (World::kMaxEntities + 63U) / 64U;

  std::array<Slot, kSetCapacity> m_slots{};
  std::array<renderer::InstanceSetDraw, kSetCapacity> m_sets =
      std::array<renderer::InstanceSetDraw, kSetCapacity>();
  /// One bit per entity index whose scatter is in the list.
  std::array<std::uint64_t, kEntityWords> m_drawn{};
  renderer::InstanceSetList m_list{};
};

} // namespace engine::runtime
