// Implements the ParticleEmitter runtime declared in particle_emitters.h,
// on the CPU particle simulation (particle_simulation.h).

#include "engine/runtime/particle_emitters.h"

#include <cstdio>
#include <utility>

#include "engine/core/hash.h"
#include "engine/core/logging.h"

namespace engine::runtime {

namespace {

/// Reports, once per emitter start, why it shows nothing.
void report_empty(Entity entity, const char *why) noexcept {
  char message[192] = {};
  std::snprintf(message, sizeof(message),
                "particle emitter on entity %u shows nothing: %s",
                static_cast<unsigned>(entity.index), why);
  core::log_message(core::LogLevel::Warning, "particles", message);
}

/// Where the emitter is: its entity's composed world position and
/// rotation.
ParticleEmitterPlacement placement_of_entity(
    const World &world, Entity entity,
    const ParticleEmitterComponent &emitter) noexcept {
  ParticleEmitterPlacement placement{};
  placement.worldSpace = emitter.worldSpace;
  const WorldTransform *transform = world.get_world_transform_read_ptr(entity);
  if (transform != nullptr) {
    placement.position = transform->position;
    placement.rotation = transform->rotation;
  }
  return placement;
}

/// The emitter's random seed: its own, or one derived from its entity so
/// that two emitters of one asset differ but a run repeats.
std::uint64_t emitter_seed(Entity entity,
                           const ParticleEmitterComponent &emitter) noexcept {
  std::uint64_t hash = core::kFnv1a64Offset;
  const std::uint64_t key =
      (emitter.seed != 0U)
          ? emitter.seed
          : ((static_cast<std::uint64_t>(entity.index) << 32U) |
             entity.generation);
  for (int shift = 0; shift < 64; shift += 8) {
    hash = core::fnv1a_64_append(hash, static_cast<std::uint8_t>(key >> shift));
  }
  return hash;
}

} // namespace

const ParticleEmitters::Entry *
ParticleEmitters::find(Entity entity) const noexcept {
  for (const Entry &entry : m_entries) {
    if (entry.used && (entry.entity == entity)) {
      return &entry;
    }
  }
  return nullptr;
}

ParticleEmitters::Entry *ParticleEmitters::find(Entity entity) noexcept {
  return const_cast<Entry *>(std::as_const(*this).find(entity));
}

ParticleEmitters::Entry *ParticleEmitters::claim(Entity entity) noexcept {
  Entry *entry = find(entity);
  if (entry != nullptr) {
    return entry;
  }
  for (Entry &candidate : m_entries) {
    if (!candidate.used) {
      candidate.entity = entity;
      candidate.used = true;
      return &candidate;
    }
  }
  return nullptr;
}

void ParticleEmitters::release(Entry &entry) noexcept {
  entry.pool.release();
  entry.entity = Entity{};
  entry.systemRef = core::AssetRef{};
  entry.systemSlot = 0U;
  entry.placement = ParticleEmitterPlacement{};
  entry.started = false;
  entry.playRequested = false;
  entry.used = false;
}

void ParticleEmitters::sync_epoch(const World &world) noexcept {
  if (world.content_epoch() != m_contentEpoch) {
    clear();
    m_contentEpoch = world.content_epoch();
  }
}

std::uint32_t
ParticleEmitters::acquire_system(const content::AssetCatalog *catalog,
                                 const core::AssetRef &ref) noexcept {
  LoadedSystem *free = nullptr;
  for (std::size_t i = 0U; i < kMaxLoadedSystems; ++i) {
    if (m_systems[i].used && (m_systems[i].ref == ref)) {
      return static_cast<std::uint32_t>(i) + 1U;
    }
    free = ((free == nullptr) && !m_systems[i].used) ? &m_systems[i] : free;
  }
  const content::AssetMetadata *metadata =
      (catalog != nullptr) ? content::find_asset_metadata_by_ref(catalog, ref)
                           : nullptr;
  if ((free == nullptr) || (metadata == nullptr) ||
      !load_particle_system(metadata->filePath.data(), &free->desc)) {
    return 0U;
  }
  free->ref = ref;
  free->used = true;
  return static_cast<std::uint32_t>(free - m_systems) + 1U;
}

void ParticleEmitters::start(const content::AssetCatalog *catalog,
                             Entry &entry,
                             const ParticleEmitterComponent &emitter) noexcept {
  entry.started = true;
  if (entry.systemSlot == 0U) {
    entry.systemSlot = acquire_system(catalog, emitter.systemRef);
    if (entry.systemSlot == 0U) {
      report_empty(entry.entity,
                   "its Particle System names no catalogued asset that "
                   "loads, or too many assets are loaded");
      return;
    }
  }
  const ParticleSystemDesc &desc = m_systems[entry.systemSlot - 1U].desc;
  if ((entry.pool.capacity() != desc.maxParticles) &&
      !entry.pool.reset(desc.maxParticles,
                        emitter_seed(entry.entity, emitter))) {
    report_empty(entry.entity, "its particles' memory is unavailable");
    return;
  }
  entry.pool.play();
}

void ParticleEmitters::sync(const World &world,
                            const content::AssetCatalog *catalog,
                            Entity entity,
                            const ParticleEmitterComponent &emitter,
                            float dt) noexcept {
  Entry *entry = claim(entity);
  if (entry == nullptr) {
    return;
  }
  // A changed asset is a different emitter: its particles go, and the new
  // asset starts as an emitter would.
  if (!(entry->systemRef == emitter.systemRef) || !emitter.enabled) {
    release(*entry);
    entry->entity = entity;
    entry->systemRef = emitter.systemRef;
    entry->used = true;
  }
  if (!emitter.enabled) {
    return;
  }
  if (entry->playRequested || (!entry->started && emitter.playOnStart)) {
    entry->playRequested = false;
    start(catalog, *entry, emitter);
  }
  entry->placement = placement_of_entity(world, entity, emitter);
  if ((entry->systemSlot != 0U) && (entry->pool.capacity() > 0U)) {
    entry->pool.step(m_systems[entry->systemSlot - 1U].desc, entry->placement,
                     dt);
  }
}

void ParticleEmitters::step(const World &world,
                            const content::AssetCatalog *catalog,
                            float dt) noexcept {
  sync_epoch(world);
  // An emitter whose component or entity went disappears with it.
  for (Entry &entry : m_entries) {
    if (entry.used && !world.has_particle_emitter(entry.entity)) {
      release(entry);
    }
  }
  world.for_each<ParticleEmitterComponent>(
      [&](Entity entity, const ParticleEmitterComponent &emitter) noexcept {
        sync(world, catalog, entity, emitter, dt);
      });
}

void ParticleEmitters::clear() noexcept {
  for (Entry &entry : m_entries) {
    if (entry.used) {
      release(entry);
    }
  }
  for (LoadedSystem &system : m_systems) {
    system.used = false;
  }
}

bool ParticleEmitters::command(const World &world, Entity entity,
                               ParticleEmitterCommand command) noexcept {
  // A command on a World whose content was just replaced belongs to the
  // new content, so the old entries go first.
  sync_epoch(world);
  Entry *entry = world.has_particle_emitter(entity) ? claim(entity) : nullptr;
  if (entry == nullptr) {
    return false;
  }
  switch (command) {
  case ParticleEmitterCommand::Play:
    entry->playRequested = true;
    return true;
  case ParticleEmitterCommand::Stop:
    entry->started = true;
    entry->playRequested = false;
    entry->pool.stop();
    return true;
  case ParticleEmitterCommand::Clear:
    entry->pool.clear();
    return true;
  }
  return false;
}

const ParticlePool *ParticleEmitters::pool_of(Entity entity) const noexcept {
  const Entry *entry = find(entity);
  return ((entry != nullptr) && (entry->pool.capacity() > 0U)) ? &entry->pool
                                                                : nullptr;
}

const ParticleSystemDesc *
ParticleEmitters::system_of(Entity entity) const noexcept {
  const Entry *entry = find(entity);
  return ((entry != nullptr) && (entry->systemSlot != 0U))
             ? &m_systems[entry->systemSlot - 1U].desc
             : nullptr;
}

ParticleEmitterPlacement
ParticleEmitters::placement_of(Entity entity) const noexcept {
  const Entry *entry = find(entity);
  return (entry != nullptr) ? entry->placement : ParticleEmitterPlacement{};
}

} // namespace engine::runtime
