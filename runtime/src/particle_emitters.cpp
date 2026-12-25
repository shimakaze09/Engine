// Implements the ParticleEmitter runtime declared in particle_emitters.h,
// on the CPU particle simulation (particle_simulation.h), and lays its
// particles out for the renderer's particle pass.

#include "engine/runtime/particle_emitters.h"

#include <cstdio>
#include <new>
#include <utility>

#include "engine/core/hash.h"
#include "engine/core/logging.h"
#include "engine/math/transform.h"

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

/// Where the emitter is: its entity's composed world position, and the
/// rotation that points its +Y axis, along which its shapes open, the way the
/// entity's model has it, mirrored or not.
ParticleEmitterPlacement placement_of_entity(
    const World &world, Entity entity,
    const ParticleEmitterComponent &emitter) noexcept {
  ParticleEmitterPlacement placement{};
  placement.worldSpace = emitter.worldSpace;
  const WorldTransform *transform = world.get_world_transform_read_ptr(entity);
  if (transform != nullptr) {
    placement.position = transform->position;
    placement.rotation =
        math::facing_rotation(transform->rotation, transform->scale);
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

renderer::ParticleBlendMode draw_blend(ParticleBlend blend) noexcept {
  return (blend == ParticleBlend::Additive)
             ? renderer::ParticleBlendMode::Additive
             : renderer::ParticleBlendMode::Alpha;
}

} // namespace

ParticleEmitters::~ParticleEmitters() noexcept {
  clear();
  delete[] m_instances;
}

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
  load_texture(catalog, *free);
  return static_cast<std::uint32_t>(free - m_systems) + 1U;
}

void ParticleEmitters::load_texture(const content::AssetCatalog *catalog,
                                    LoadedSystem &system) noexcept {
  system.texture = renderer::TextureHandle{};
  const content::AssetMetadata *metadata =
      (catalog != nullptr)
          ? content::find_asset_metadata_by_ref(catalog, system.desc.texture)
          : nullptr;
  if ((m_textures.load == nullptr) || (metadata == nullptr)) {
    return;
  }
  system.texture = m_textures.load(metadata->filePath.data(),
                                   m_textures.userData);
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
  if (m_instances == nullptr) {
    m_instances = new (std::nothrow) renderer::ParticleInstance[kMaxDrawnParticles];
  }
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
  build_draw_list();
}

bool ParticleEmitters::append_batch(const Entry &entry) noexcept {
  const ParticleSystemDesc &desc = m_systems[entry.systemSlot - 1U].desc;
  const std::size_t room = kMaxDrawnParticles - m_drawList.instanceCount;
  const std::uint32_t count = static_cast<std::uint32_t>(
      (entry.pool.alive_count() < room) ? entry.pool.alive_count() : room);
  renderer::ParticleBatch &batch = m_batches[m_drawList.batchCount];
  batch.texture = m_systems[entry.systemSlot - 1U].texture;
  batch.blend = draw_blend(desc.blend);
  batch.softness = desc.softness;
  batch.sheetColumns = desc.sheetColumns;
  batch.sheetRows = desc.sheetRows;
  batch.center = entry.placement.position;
  batch.firstInstance = static_cast<std::uint32_t>(m_drawList.instanceCount);
  batch.instanceCount = count;
  for (std::uint32_t i = 0U; i < count; ++i) {
    const ParticleLook look = entry.pool.look(desc, entry.placement, i);
    renderer::ParticleInstance &instance =
        m_instances[m_drawList.instanceCount + i];
    instance.positionSize = math::Vec4(look.position.x, look.position.y,
                                       look.position.z, look.size);
    instance.color = look.color;
    instance.rotationFrame =
        math::Vec4(look.rotation, static_cast<float>(look.frame), 0.0F, 0.0F);
  }
  m_drawList.instanceCount += count;
  ++m_drawList.batchCount;
  return count == entry.pool.alive_count();
}

void ParticleEmitters::build_draw_list() noexcept {
  m_drawList = renderer::ParticleDrawList{};
  if (m_instances == nullptr) {
    return;
  }
  m_drawList.batches = m_batches;
  m_drawList.instances = m_instances;
  bool complete = true;
  for (const Entry &entry : m_entries) {
    if (entry.used && (entry.systemSlot != 0U) &&
        (entry.pool.alive_count() > 0U) &&
        (m_drawList.instanceCount < kMaxDrawnParticles)) {
      complete = append_batch(entry) && complete;
    }
  }
  if (!complete && !m_drawOverflowReported) {
    m_drawOverflowReported = true;
    core::log_message(core::LogLevel::Warning, "particles",
                      "more particles are alive than the draw list holds; "
                      "the newest are not drawn");
  }
}

void ParticleEmitters::clear() noexcept {
  for (Entry &entry : m_entries) {
    if (entry.used) {
      release(entry);
    }
  }
  for (LoadedSystem &system : m_systems) {
    if (system.used && (m_textures.release != nullptr) &&
        !(system.texture == renderer::TextureHandle{})) {
      m_textures.release(system.texture, m_textures.userData);
    }
    system = LoadedSystem{};
  }
  m_drawList = renderer::ParticleDrawList{};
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
