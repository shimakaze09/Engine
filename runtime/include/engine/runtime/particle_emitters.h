// Declares the runtime side of ParticleEmitter components: during play it
// starts each enabled emitter that plays on start, steps every emitter's
// particles at the fixed step from its entity's world transform, and
// forgets an emitter when its component or entity goes or the World's
// content is replaced. Scripts and agents play, stop and clear an
// emitter through command(). The particle pools and the loaded Particle
// System assets are runtime state held here, never in the component.

#pragma once

#include <cstddef>
#include <cstdint>

#include "engine/content/asset_catalog.h"
#include "engine/runtime/particle_simulation.h"
#include "engine/runtime/particle_system.h"
#include "engine/runtime/world.h"

namespace engine::runtime {

/// The particle pools of ParticleEmitter components, one entry per
/// emitter.
class ParticleEmitters final {
public:
  /// Distinct Particle System assets loaded at once.
  static constexpr std::size_t kMaxLoadedSystems = 64U;

  ParticleEmitters() noexcept = default;
  ParticleEmitters(const ParticleEmitters &) = delete;
  ParticleEmitters &operator=(const ParticleEmitters &) = delete;

  /// One fixed step of play, `dt` seconds: steps every emitter in `world`
  /// as the header says, loading each asset through `catalog` (its
  /// AssetRef's catalogued path) the first time an emitter needs it. An
  /// asset that names nothing catalogued, or will not load, is reported
  /// once per emitter, and the emitter stays empty. Main thread, after
  /// the step's scripts; allocates only when an emitter starts.
  void step(const World &world, const content::AssetCatalog *catalog,
            float dt) noexcept;

  /// Frees every pool and forgets every emitter and loaded asset: the end
  /// of play.
  void clear() noexcept;

  /// Applies `command` to `entity`'s emitter; false, changing nothing,
  /// when the entity has no ParticleEmitter or every emitter slot is held.
  /// Play starts it at the next step(), whatever playOnStart says; Stop
  /// lets its particles live out their lives and emits nothing more until
  /// the next Play. Main thread; allocates nothing.
  bool command(const World &world, Entity entity,
               ParticleEmitterCommand command) noexcept;

  /// `entity`'s pool, or null when it has none started.
  const ParticlePool *pool_of(Entity entity) const noexcept;
  /// The asset `entity`'s emitter plays, or null while none is loaded.
  const ParticleSystemDesc *system_of(Entity entity) const noexcept;
  /// Where `entity`'s emitter was at its last step.
  ParticleEmitterPlacement placement_of(Entity entity) const noexcept;

private:
  struct Entry final {
    Entity entity{};
    core::AssetRef systemRef{};
    /// Index into m_systems + 1; 0 while no asset is loaded.
    std::uint32_t systemSlot = 0U;
    ParticlePool pool{};
    ParticleEmitterPlacement placement{};
    /// Started (or tried to start) since it was last enabled, so a missing
    /// asset is not retried, nor a stopped one restarted, every step.
    bool started = false;
    bool playRequested = false;
    bool used = false;
  };
  struct LoadedSystem final {
    core::AssetRef ref{};
    ParticleSystemDesc desc{};
    bool used = false;
  };

  Entry *find(Entity entity) noexcept;
  const Entry *find(Entity entity) const noexcept;
  Entry *claim(Entity entity) noexcept;
  void release(Entry &entry) noexcept;
  void sync_epoch(const World &world) noexcept;
  /// The slot + 1 of the loaded asset `ref` names, loading it first; 0
  /// when it names nothing catalogued, will not load, or the table is
  /// full.
  std::uint32_t acquire_system(const content::AssetCatalog *catalog,
                               const core::AssetRef &ref) noexcept;
  void start(const content::AssetCatalog *catalog, Entry &entry,
             const ParticleEmitterComponent &emitter) noexcept;
  void sync(const World &world, const content::AssetCatalog *catalog,
            Entity entity, const ParticleEmitterComponent &emitter,
            float dt) noexcept;

  Entry m_entries[World::kMaxParticleEmitterComponents]{};
  LoadedSystem m_systems[kMaxLoadedSystems]{};
  std::uint32_t m_contentEpoch = 0U;
};

} // namespace engine::runtime
