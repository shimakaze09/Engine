// Declares DrawKindScan, which looks through a World for the kinds of draw
// (draw_kind.h) its entities give, and hands out one sample of each. It
// looks at a few entities at a time and goes round and round, since meshes
// load, materials change and entities appear at any moment.

#pragma once

#include <array>
#include <bitset>
#include <cstddef>
#include <cstdint>
#include <span>

#include "draw_kind.h"
#include "engine/content/asset_metadata.h"
#include "engine/renderer/asset_database.h"
#include "engine/renderer/command_buffer_builder.h"
#include "engine/renderer/material.h"
#include "engine/renderer/mesh_loader.h"
#include "engine/runtime/world.h"

namespace engine::runtime {

/// Where a scan reads what an entity draws.
struct DrawKindSources final {
  const World *world = nullptr;
  const renderer::AssetDatabase *database = nullptr;
  const renderer::GpuMeshRegistry *meshes = nullptr;
  /// The camera's overlay layers: a mesh on one of them draws as an overlay.
  std::uint32_t overlayMask = 0U;
};

/// One draw of a kind: what it takes to draw another of the same kind.
struct DrawKindSample final {
  DrawKind kind = 0U;
  renderer::MeshHandle mesh = renderer::kInvalidMeshHandle;
  /// The mesh's section the draw covers, and its material.
  std::uint8_t section = 0U;
  renderer::Material material{};
  DrawUse use{};
};

/// The kinds of draw a World holds, each sampled once. Owns fixed storage and
/// allocates nothing. One thread at a time: the runtime looks from a
/// render-prep job and reads the samples on the main thread once the frame's
/// graph has drained.
class DrawKindScan final {
public:
  /// Samples waiting to be taken at most. A look that finds one more kind
  /// stops there, and the next one goes on from the same entity.
  static constexpr std::size_t kMaxSamples = 16U;

  /// Looks at the next `entities` of the World's entities, at most one round
  /// of them, and adds a sample of every kind not met before. A draw whose
  /// mesh is not loaded is left for a later round. A World with other
  /// content than the last look's starts a new round, without the samples
  /// still waiting from the old one. Inside the World's render phases, or
  /// it finds nothing; any thread.
  void look(const DrawKindSources &sources, std::size_t entities) noexcept;

  /// The samples waiting, in the order they were found.
  std::span<const DrawKindSample> samples() const noexcept {
    return {m_samples.data(), m_sampleCount};
  }
  /// Removes the first `count` samples, whose kinds stay known.
  void take(std::size_t count) noexcept;
  /// Lets `kind` be found again.
  void forget(DrawKind kind) noexcept { m_known[kind] = false; }
  /// Lets every kind be found again, from a new round.
  void forget_all() noexcept;

  /// Whether the looks since the last new kind, or since the round started
  /// over, have gone past as many entities as the World has.
  bool complete() const noexcept { return m_complete; }

private:
  /// Starts a new round, dropping the samples nobody took.
  void start_over() noexcept;
  // Each of these looks at one thing an entity draws; false when a new kind
  // no longer fits.
  bool look_at(const DrawKindSources &sources, Entity entity,
               const WorldTransform &transform) noexcept;
  bool look_at_mesh(const DrawKindSources &sources, Entity entity,
                    const MeshComponent &component, bool mirrored) noexcept;
  bool look_at_foliage(const DrawKindSources &sources,
                       const FoliagePatchComponent &foliage,
                       bool mirrored) noexcept;
  bool look_at_asset(const DrawKindSources &sources, content::AssetId id,
                     const renderer::Material &material, DrawUse use) noexcept;
  bool add(DrawKindSample sample, const renderer::GpuMesh &mesh) noexcept;

  std::bitset<kDrawKindCount> m_known{};
  std::array<DrawKindSample, kMaxSamples> m_samples =
      std::array<DrawKindSample, kMaxSamples>();
  std::size_t m_sampleCount = 0U;
  /// Where among the World's transforms the next look starts, and how many
  /// entities in a row gave nothing new.
  std::size_t m_next = 0U;
  std::size_t m_nothingNew = 0U;
  bool m_complete = false;
  std::uint32_t m_contentEpoch = 0U;
};

} // namespace engine::runtime
