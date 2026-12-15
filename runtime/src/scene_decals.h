// Declares SceneDecals, which turns the World's decals into the decal
// list both render views draw each frame: each decal's box placed where
// its entity is drawn, its material's colour, opacity and texture, in its
// sort order.

#pragma once

#include <array>
#include <cstddef>
#include <cstdint>

#include "engine/renderer/asset_database.h"
#include "engine/renderer/decal_draw.h"
#include "engine/runtime/world.h"

namespace engine::runtime {

/// The frame's decal list and the fixed storage it is built in: one slot
/// per decal the World can hold, so collecting never allocates.
class SceneDecals final {
public:
  /// Rebuilds the list from `world`: every decal whose material is loaded
  /// and whose box has a finite inverse, at `alpha` of the way from its
  /// entity's previous fixed-step pose to its current one (as its meshes
  /// are drawn), ordered by sort order and then by entity index. A decal
  /// whose material names nothing or is not loaded yet is left out, and
  /// a null `database` leaves the list empty. Main thread; allocates
  /// nothing.
  void collect(const World &world, const renderer::AssetDatabase *database,
               float alpha) noexcept;

  /// The list collect last built; its storage is this object's, and stays
  /// valid until the next collect.
  const renderer::DecalDrawList &draw_list() const noexcept { return m_list; }

private:
  /// A collected decal's place in the draw order.
  struct Key final {
    std::int32_t sortOrder = 0;
    std::uint32_t entityIndex = 0U;
    std::uint32_t slot = 0U;
  };

  using Draws = std::array<renderer::DecalDraw, World::kMaxDecalComponents>;
  Draws m_collected = Draws();
  Draws m_sorted = Draws();
  std::array<Key, World::kMaxDecalComponents> m_keys =
      std::array<Key, World::kMaxDecalComponents>();
  renderer::DecalDrawList m_list{};
};

} // namespace engine::runtime
