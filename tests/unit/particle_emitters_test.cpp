// Verifies the ParticleEmitter runtime (particle_emitters.h) against a
// World and a catalog naming one Particle System asset:
//
// - an enabled emitter that plays on start emits at its entity, and one
//   that does not waits for Play;
// - below a mirrored and stretched parent it emits the way its model points;
// - between two steps its particles are carried by the matrix its entity's
//   mesh is drawn with, and without a pose from before the step they are
//   where it ended;
// - an emitter that is disabled or gone shows nothing, step or none;
// - disabling it, removing it or destroying its entity frees its pool;
// - an asset that names nothing catalogued leaves the emitter empty;
// - Stop lets particles live out their lives and Clear removes them;
// - a World whose content is replaced forgets every emitter;
// - two Worlds stepped alike give the same particles;
// - the draw list holds one batch per emitter with particles, carrying its
//   asset's texture, blend, softness and sheet, and one instance per live
//   particle; a texture loads once per asset and is released at clear.

#include "../test_harness.h"

#include "engine/content/asset_catalog.h"
#include "engine/core/logging.h"
#include "engine/core/vfs.h"
#include "engine/math/mat4.h"
#include "engine/math/quat.h"
#include "engine/math/transform.h"
#include "engine/math/vec3.h"
#include "engine/math/vec4.h"
#include "engine/runtime/particle_emitters.h"

#include <cstddef>
#include <cstring>
#include <filesystem>
#include <fstream>
#include <initializer_list>
#include <memory>
#include <new>
#include <system_error>

namespace {

namespace rt = engine::runtime;
using engine::runtime::Entity;
using engine::runtime::ParticleEmitterComponent;
using engine::runtime::ParticleEmitters;
using engine::runtime::World;

engine::tests::TestContext g_tests;

constexpr float kStep = 1.0F / 64.0F;
/// Some units in the last place of coordinates below 32, for places that went
/// through a rotation or two.
constexpr float kRounding = 2.0e-5F;
const engine::core::AssetRef kSparkRef{
    engine::core::AssetGuid{0x5a5a5a5a5a5a5a5aULL, 0x1111222233334444ULL}, 0U};
const engine::core::AssetRef kMissingRef{
    engine::core::AssetGuid{0x0b0b0b0b0b0b0b0bULL, 0x5555666677778888ULL}, 0U};
const engine::core::AssetRef kGlowRef{
    engine::core::AssetGuid{0x6c6c6c6c6c6c6c6cULL, 0x9999aaaabbbbccccULL}, 0U};
const engine::core::AssetRef kGlowTextureRef{
    engine::core::AssetGuid{0x7d7d7d7d7d7d7d7dULL, 0xddddeeeeffff0000ULL}, 0U};
/// The handle the stand-in texture loader gives every texture.
constexpr engine::renderer::TextureHandle kGlowTexture{77U};

bool register_asset(engine::content::AssetCatalog *catalog,
                    std::uint64_t assetId, engine::content::AssetTypeTag tag,
                    const engine::core::AssetRef &ref, const char *path) {
  engine::content::AssetMetadata record{};
  record.assetId = assetId;
  record.typeTag = tag;
  record.ref = ref;
  engine::content::write_metadata_path(&record.filePath, path);
  return engine::content::register_asset_metadata(catalog, record);
}

bool register_assets(engine::content::AssetCatalog *catalog) {
  using engine::content::AssetTypeTag;
  return register_asset(catalog, 9001U, AssetTypeTag::ParticleSystem,
                        kSparkRef, "fx/spark.particles") &&
         register_asset(catalog, 9002U, AssetTypeTag::ParticleSystem,
                        kGlowRef, "fx/glow.particles") &&
         register_asset(catalog, 9003U, AssetTypeTag::Texture,
                        kGlowTextureRef, "fx/glow.png");
}

/// An additive, textured, soft asset on a 2 x 2 sheet.
bool save_glow_system() {
  rt::ParticleSystemDesc desc{};
  desc.rate = 32.0F;
  desc.lifetime = rt::ParticleRange{100.0F, 100.0F};
  desc.size = rt::ParticleRange{0.5F, 0.5F};
  desc.texture = kGlowTextureRef;
  desc.blend = rt::ParticleBlend::Additive;
  desc.softness = 0.25F;
  desc.sheetColumns = 2U;
  desc.sheetRows = 2U;
  return rt::save_particle_system("fx/glow.particles", desc);
}

/// Counts what the stand-in texture loader was asked to do.
struct TextureLog final {
  int loads = 0;
  int releases = 0;
  bool releasedTheLoaded = true;
};

rt::TextureLoaderHooks logging_loader(TextureLog *log) {
  rt::TextureLoaderHooks loader{};
  loader.load = [](const char *path, void *user) noexcept {
    ++static_cast<TextureLog *>(user)->loads;
    return (std::strcmp(path, "fx/glow.png") == 0)
               ? kGlowTexture
               : engine::renderer::TextureHandle{};
  };
  loader.release = [](engine::renderer::TextureHandle texture,
                      void *user) noexcept {
    TextureLog *log = static_cast<TextureLog *>(user);
    ++log->releases;
    log->releasedTheLoaded = log->releasedTheLoaded && (texture == kGlowTexture);
  };
  loader.userData = log;
  return loader;
}

Entity make_emitter(World &world, const engine::core::AssetRef &ref,
                    bool playOnStart, float height = 5.0F) {
  rt::Transform transform{};
  transform.position = engine::math::Vec3(0.0F, height, 0.0F);
  const Entity entity = world.create_scene_object(transform);
  ParticleEmitterComponent emitter{};
  emitter.systemRef = ref;
  emitter.playOnStart = playOnStart;
  return world.add_particle_emitter(entity, emitter) ? entity
                                                     : rt::kInvalidEntity;
}

void step(ParticleEmitters &emitters, World &world,
          const engine::content::AssetCatalog *catalog, int steps) {
  static_cast<void>(world.update_transforms_range(0U, world.transform_count()));
  for (int i = 0; i < steps; ++i) {
    emitters.step(world, catalog, kStep);
  }
}

std::uint32_t alive(const ParticleEmitters &emitters, Entity entity) {
  const rt::ParticlePool *pool = emitters.pool_of(entity);
  return (pool != nullptr) ? pool->alive_count() : 0U;
}

void check_lifecycle(World &world,
                     const engine::content::AssetCatalog *catalog) {
  ParticleEmitters emitters{};
  const Entity entity = make_emitter(world, kSparkRef, true);
  step(emitters, world, catalog, 64);
  g_tests.check(alive(emitters, entity) == 16U,
                "an emitter that plays on start emits at its asset's rate");
  const rt::ParticlePool *pool = emitters.pool_of(entity);
  // The newest particle spawned this step and has not moved yet.
  g_tests.check((pool != nullptr) &&
                    (pool->particles()[pool->alive_count() - 1U].position.y ==
                     5.0F),
                "its particles start at its entity");

  ParticleEmitterComponent emitter{};
  static_cast<void>(world.get_particle_emitter(entity, &emitter));
  emitter.enabled = false;
  static_cast<void>(world.add_particle_emitter(entity, emitter));
  step(emitters, world, catalog, 1);
  g_tests.check(emitters.pool_of(entity) == nullptr,
                "disabling an emitter frees its particles");
  emitter.enabled = true;
  static_cast<void>(world.add_particle_emitter(entity, emitter));
  step(emitters, world, catalog, 1);
  g_tests.check(emitters.pool_of(entity) != nullptr,
                "enabling it again starts it again");

  static_cast<void>(world.remove_particle_emitter(entity));
  step(emitters, world, catalog, 1);
  g_tests.check(emitters.pool_of(entity) == nullptr,
                "removing the component frees its particles");
  static_cast<void>(world.destroy_entity(entity));

  const Entity missing = make_emitter(world, kMissingRef, true);
  step(emitters, world, catalog, 4);
  g_tests.check((emitters.pool_of(missing) == nullptr) &&
                    (emitters.system_of(missing) == nullptr),
                "an asset that names nothing catalogued shows nothing");
  static_cast<void>(world.destroy_entity(missing));
}

void check_commands(World &world,
                    const engine::content::AssetCatalog *catalog) {
  ParticleEmitters emitters{};
  const Entity entity = make_emitter(world, kSparkRef, false);
  step(emitters, world, catalog, 16);
  g_tests.check(emitters.pool_of(entity) == nullptr,
                "an emitter that does not play on start waits");
  g_tests.check(emitters.command(world, entity, rt::ParticleEmitterCommand::Play),
                "Play reaches an emitter");
  step(emitters, world, catalog, 64);
  const std::uint32_t playing = alive(emitters, entity);
  g_tests.check(playing == 16U, "Play starts it");
  static_cast<void>(
      emitters.command(world, entity, rt::ParticleEmitterCommand::Stop));
  step(emitters, world, catalog, 64);
  g_tests.check(alive(emitters, entity) == playing,
                "Stop emits nothing more and keeps the living particles");
  static_cast<void>(
      emitters.command(world, entity, rt::ParticleEmitterCommand::Clear));
  g_tests.check(alive(emitters, entity) == 0U,
                "Clear removes the living particles");
  g_tests.check(!emitters.command(world, rt::kInvalidEntity,
                                  rt::ParticleEmitterCommand::Play),
                "a command on an entity without an emitter is refused");
  static_cast<void>(world.destroy_entity(entity));
}

void check_content_replaced(const engine::content::AssetCatalog *catalog) {
  std::unique_ptr<World> world(new (std::nothrow) World());
  if (world == nullptr) {
    g_tests.fail("allocate a world");
    return;
  }
  ParticleEmitters emitters{};
  const Entity entity = make_emitter(*world, kSparkRef, true);
  step(emitters, *world, catalog, 8);
  g_tests.check(alive(emitters, entity) == 2U, "it emitted before");
  world->mark_content_replaced(world->content_epoch());
  // A step of no time adds nothing, so what is left is what survived.
  emitters.step(*world, catalog, 0.0F);
  g_tests.check(alive(emitters, entity) == 0U,
                "replacing the World's content forgets every emitter's "
                "particles");
}

void check_determinism(const engine::content::AssetCatalog *catalog) {
  std::uint64_t hashes[2] = {};
  for (std::uint64_t &hash : hashes) {
    std::unique_ptr<World> world(new (std::nothrow) World());
    ParticleEmitters emitters{};
    const Entity entity =
        (world != nullptr) ? make_emitter(*world, kSparkRef, true) : Entity{};
    if (world != nullptr) {
      step(emitters, *world, catalog, 100);
    }
    const rt::ParticlePool *pool = emitters.pool_of(entity);
    hash = (pool != nullptr) ? pool->state_hash() : 0U;
  }
  g_tests.check((hashes[0] != 0U) && (hashes[0] == hashes[1]),
                "two Worlds stepped alike give the same particles");
}

/// Whether every particle of `entity` lies ahead of `from` along `way`, a unit
/// vector, and there is one at all.
bool strewn_along(const ParticleEmitters &emitters, Entity entity,
                  const engine::math::Vec3 &from,
                  const engine::math::Vec3 &way) {
  const rt::ParticlePool *pool = emitters.pool_of(entity);
  const rt::ParticleSystemDesc *desc = emitters.system_of(entity);
  if ((pool == nullptr) || (desc == nullptr) || (pool->alive_count() == 0U)) {
    return false;
  }
  const rt::ParticleEmitterPlacement placement = emitters.placement_of(entity);
  bool along = true;
  bool left = false;
  for (std::uint32_t i = 0U; i < pool->alive_count(); ++i) {
    const engine::math::Vec3 gone =
        engine::math::sub(pool->look(*desc, placement, i).position, from);
    const float far = engine::math::dot(gone, way);
    along = along && (far >= 0.0F) &&
            (engine::math::length(engine::math::sub(
                 gone, engine::math::mul(way, far))) <= kRounding);
    left = left || (far > 0.5F);
  }
  return along && left;
}

/// EXPECTATION (#1690): a turned emitter below a stretched parent mirrored
/// along any of its axes sends its sparks, which leave along +y, where the +y
/// axis of a model in its place points.
void check_mirrored(World &world,
                    const engine::content::AssetCatalog *catalog) {
  using engine::math::Vec3;
  rt::Transform mirror{};
  mirror.position = Vec3(1.0F, 2.0F, 3.0F);
  mirror.rotation = engine::math::from_axis_angle(Vec3(0.0F, 0.6F, 0.8F), 0.7F);
  const Entity parent = world.create_scene_object(mirror);
  for (unsigned axes = 0U; axes < 8U; ++axes) {
    mirror.scale = Vec3(((axes & 1U) != 0U) ? -2.0F : 2.0F,
                        ((axes & 2U) != 0U) ? -1.0F : 1.0F,
                        ((axes & 4U) != 0U) ? -0.5F : 0.5F);
    const Entity entity = make_emitter(world, kSparkRef, true);
    rt::Transform seat{};
    seat.position = Vec3(0.5F, 1.0F, -1.0F);
    seat.rotation = engine::math::from_axis_angle(Vec3(0.6F, 0.0F, 0.8F), 1.1F);
    seat.parentId = world.persistent_id(parent);
    const bool seated = world.add_transform(parent, mirror) &&
                        world.add_transform(entity, seat);
    world.begin_transform_phase();
    world.end_frame_phase();
    ParticleEmitters emitters{};
    step(emitters, world, catalog, 64);
    const engine::math::Mat4 model = engine::math::mul(
        engine::math::compose_trs(mirror.position, mirror.rotation,
                                  mirror.scale),
        engine::math::compose_trs(seat.position, seat.rotation, seat.scale));
    g_tests.check(
        seated &&
            strewn_along(emitters, entity,
                         engine::math::transform_point(model, Vec3()),
                         engine::math::normalize(engine::math::transform_vector(
                             model, Vec3(0.0F, 1.0F, 0.0F)))),
        "sparks leave where the emitter's model points");
    static_cast<void>(world.destroy_entity(entity));
  }
  static_cast<void>(world.destroy_entity(parent));
}

/// `model` with its axes a unit long.
engine::math::Mat4 unscaled(engine::math::Mat4 model) noexcept {
  for (std::size_t axis = 0U; axis < 3U; ++axis) {
    engine::math::Vec4 &way = model.columns[axis];
    way = engine::math::div(
        way, engine::math::length(engine::math::Vec3(way.x, way.y, way.z)));
  }
  return model;
}

/// Whether the draw list is the `count` oldest particles of `entity`'s local
/// space emitter where `model` has them, `alpha` of the way through the last
/// step.
bool carried_by(const ParticleEmitters &emitters, Entity entity,
                const engine::math::Mat4 &model, float alpha,
                std::uint32_t count) {
  using engine::math::Vec3;
  const rt::ParticlePool *pool = emitters.pool_of(entity);
  const engine::renderer::ParticleDrawList &list = emitters.draw_list();
  if ((pool == nullptr) || (count == 0U) || (pool->alive_count() < count) ||
      (list.batchCount != 1U) || (list.instanceCount != count)) {
    return false;
  }
  const engine::math::Mat4 frame = unscaled(model);
  const auto near = [](const Vec3 &a, const Vec3 &b) noexcept {
    return engine::math::length(engine::math::sub(a, b)) <= kRounding;
  };
  bool carried = near(list.batches[0].center,
                      engine::math::transform_point(frame, Vec3()));
  for (std::uint32_t i = 0U; i < count; ++i) {
    const rt::Particle &particle = pool->particles()[i];
    const engine::math::Vec4 &drawn = list.instances[i].positionSize;
    carried = carried &&
              near(Vec3(drawn.x, drawn.y, drawn.z),
                   engine::math::transform_point(
                       frame, engine::math::lerp(particle.previousPosition,
                                                 particle.position, alpha)));
  }
  return carried;
}

/// EXPECTATION (#1692): the particles that travel with their emitter show, at
/// every moment of a step, where the matrix of its entity's mesh has them,
/// each as far on its own way, and the one the step emits shows at its end.
/// Once the World holds no pose from before the step, all of them show where
/// it ended, as the mesh does.
void check_carried(World &world, const engine::content::AssetCatalog *catalog,
                   const engine::core::AssetRef &ref,
                   const engine::math::Vec3 &scale) {
  using engine::math::Mat4;
  using engine::math::Vec3;
  rt::Transform pose{};
  pose.position = Vec3(1.0F, 2.0F, 3.0F);
  pose.rotation = engine::math::from_axis_angle(Vec3(0.0F, 0.6F, 0.8F), 0.7F);
  pose.scale = scale;
  const Entity parent = world.create_scene_object(pose);
  const Entity entity = make_emitter(world, ref, true);
  rt::Transform seat{};
  seat.position = Vec3(0.5F, 1.0F, -1.0F);
  seat.rotation = engine::math::from_axis_angle(Vec3(0.6F, 0.0F, 0.8F), 1.1F);
  seat.parentId = world.persistent_id(parent);
  ParticleEmitterComponent emitter{};
  static_cast<void>(world.get_particle_emitter(entity, &emitter));
  emitter.worldSpace = false;
  g_tests.check(world.add_transform(entity, seat) &&
                    world.add_particle_emitter(entity, emitter),
                "an emitter rides on a carrier");
  world.begin_transform_phase();
  world.end_frame_phase();
  ParticleEmitters emitters{};
  step(emitters, world, catalog, 7);

  world.begin_update_phase();
  world.end_frame_phase();
  pose.position = Vec3(2.0F, 1.5F, 3.5F);
  pose.rotation = engine::math::from_axis_angle(Vec3(0.0F, 0.6F, 0.8F), 1.5F);
  static_cast<void>(world.add_transform(parent, pose));
  world.begin_transform_phase();
  world.end_frame_phase();
  step(emitters, world, catalog, 1);

  const std::uint32_t all = alive(emitters, entity);
  const Mat4 *before = world.get_previous_world_matrix(entity);
  const Mat4 now = world.get_world_transform_read_ptr(entity)->matrix;
  g_tests.check((all > 1U) && (before != nullptr),
                "particles are under way when the carrier moves");
  for (const float alpha : {0.0F, 0.25F, 0.9F}) {
    emitters.collect(world, alpha);
    g_tests.check(
        (before != nullptr) &&
            carried_by(emitters, entity,
                       engine::math::interpolate_transform(*before, now, alpha),
                       alpha, all - 1U),
        "between two steps they are where the matrix of the mesh has them");
  }
  emitters.collect(world, 1.0F);
  g_tests.check(carried_by(emitters, entity, now, 1.0F, all),
                "and at the step's end, with the one it emitted");
  world.clear_world_transform_history();
  emitters.collect(world, 0.25F);
  g_tests.check(carried_by(emitters, entity, now, 1.0F, all),
                "with no pose from before the step they are where it ended");
  static_cast<void>(world.destroy_entity(parent));
}

/// One way an emitter stops being one between two steps.
struct Departure final {
  const char *name;
  void (*leave)(World &world, Entity entity);
};
constexpr Departure kDepartures[] = {
    {"a disabled emitter shows nothing",
     [](World &world, Entity entity) {
       ParticleEmitterComponent emitter{};
       static_cast<void>(world.get_particle_emitter(entity, &emitter));
       emitter.enabled = false;
       static_cast<void>(world.add_particle_emitter(entity, emitter));
     }},
    {"a removed emitter shows nothing",
     [](World &world, Entity entity) {
       static_cast<void>(world.remove_particle_emitter(entity));
     }},
    {"a destroyed entity's emitter shows nothing",
     [](World &world, Entity entity) {
       static_cast<void>(world.destroy_entity(entity));
     }},
    {"an emitter of replaced content shows nothing",
     [](World &world, Entity) {
       world.mark_content_replaced(world.content_epoch());
     }},
};

/// A log sink that counts the errors into the int it is registered with.
void count_errors(engine::core::LogLevel level, const char *, const char *,
                  void *count) noexcept {
  if (level == engine::core::LogLevel::Error) {
    ++*static_cast<int *>(count);
  }
}

/// EXPECTATION (#1692): a frame shows no particles of an emitter that has gone
/// since the last step, as while play is paused, and finds nothing wrong in
/// that.
void check_departures(const engine::content::AssetCatalog *catalog) {
  int errors = 0;
  const bool counted = engine::core::log_register_sink(&count_errors, &errors);
  for (const Departure &departure : kDepartures) {
    std::unique_ptr<World> world(new (std::nothrow) World());
    if (world == nullptr) {
      g_tests.fail("allocate a world");
      return;
    }
    ParticleEmitters emitters{};
    const Entity entity = make_emitter(*world, kSparkRef, true);
    step(emitters, *world, catalog, 8);
    emitters.collect(*world, 1.0F);
    const bool shown = emitters.draw_list().batchCount == 1U;
    departure.leave(*world, entity);
    emitters.collect(*world, 1.0F);
    g_tests.check(shown && (emitters.draw_list().batchCount == 0U) &&
                      (emitters.draw_list().instanceCount == 0U),
                  departure.name);
  }
  engine::core::log_unregister_sink(&count_errors, &errors);
  g_tests.check(counted && (errors == 0),
                "a frame after an emitter has gone logs no error");
}

/// The batch drawn for the emitter at `height`, or null.
const engine::renderer::ParticleBatch *
batch_at(const engine::renderer::ParticleDrawList &list, float height) {
  for (std::size_t i = 0U; i < list.batchCount; ++i) {
    if (list.batches[i].center.y == height) {
      return &list.batches[i];
    }
  }
  return nullptr;
}

/// Whether `batch`'s instances are exactly `entity`'s live particles as its
/// pool lays them out.
bool instances_match(const ParticleEmitters &emitters, Entity entity,
                     const engine::renderer::ParticleDrawList &list,
                     const engine::renderer::ParticleBatch &batch) {
  const rt::ParticlePool *pool = emitters.pool_of(entity);
  const rt::ParticleSystemDesc *desc = emitters.system_of(entity);
  if ((pool == nullptr) || (desc == nullptr) ||
      (batch.instanceCount != pool->alive_count()) ||
      (batch.firstInstance + batch.instanceCount > list.instanceCount)) {
    return false;
  }
  const rt::ParticleEmitterPlacement placement = emitters.placement_of(entity);
  bool same = true;
  for (std::uint32_t i = 0U; i < batch.instanceCount; ++i) {
    const rt::ParticleLook look = pool->look(*desc, placement, i);
    const engine::renderer::ParticleInstance &drawn =
        list.instances[batch.firstInstance + i];
    same = same && (drawn.positionSize.x == look.position.x) &&
           (drawn.positionSize.y == look.position.y) &&
           (drawn.positionSize.z == look.position.z) &&
           (drawn.positionSize.w == look.size) &&
           (drawn.color.x == look.color.x) && (drawn.color.w == look.color.w) &&
           (drawn.rotationFrame.x == look.rotation) &&
           (drawn.rotationFrame.y == static_cast<float>(look.frame));
  }
  return same;
}

void check_glow_batch(const ParticleEmitters &emitters, Entity entity,
                      const engine::renderer::ParticleDrawList &list,
                      float height) {
  const engine::renderer::ParticleBatch *batch = batch_at(list, height);
  g_tests.check((batch != nullptr) && (batch->texture == kGlowTexture) &&
                    (batch->blend ==
                     engine::renderer::ParticleBlendMode::Additive) &&
                    (batch->softness == 0.25F) &&
                    (batch->sheetColumns == 2U) && (batch->sheetRows == 2U),
                "a batch carries its asset's texture, blend, softness and "
                "sheet");
  g_tests.check((batch != nullptr) &&
                    instances_match(emitters, entity, list, *batch),
                "a batch's instances are its emitter's live particles");
}

void check_draw_list(World &world,
                     const engine::content::AssetCatalog *catalog) {
  TextureLog log{};
  {
    ParticleEmitters emitters{logging_loader(&log)};
    const Entity spark = make_emitter(world, kSparkRef, true, 1.0F);
    const Entity glowA = make_emitter(world, kGlowRef, true, 2.0F);
    const Entity glowB = make_emitter(world, kGlowRef, true, 3.0F);
    const Entity idle = make_emitter(world, kGlowRef, false, 4.0F);
    step(emitters, world, catalog, 8);
    emitters.collect(world, 1.0F);
    const engine::renderer::ParticleDrawList &list = emitters.draw_list();
    g_tests.check((list.batchCount == 3U) && (list.instanceCount == 10U),
                  "one batch per emitter with particles, one instance per "
                  "live particle");
    const engine::renderer::ParticleBatch *sparkBatch = batch_at(list, 1.0F);
    g_tests.check((sparkBatch != nullptr) &&
                      (sparkBatch->texture == engine::renderer::TextureHandle{}) &&
                      (sparkBatch->blend ==
                       engine::renderer::ParticleBlendMode::Alpha) &&
                      instances_match(emitters, spark, list, *sparkBatch),
                  "an untextured alpha asset draws untextured alpha particles");
    check_glow_batch(emitters, glowA, list, 2.0F);
    check_glow_batch(emitters, glowB, list, 3.0F);
    g_tests.check(log.loads == 1,
                  "an asset's texture loads once for every emitter of it");
    emitters.clear();
    g_tests.check((log.releases == 1) && log.releasedTheLoaded &&
                      (emitters.draw_list().batchCount == 0U),
                  "clear releases the texture and empties the draw list");
    for (const Entity entity : {spark, glowA, glowB, idle}) {
      static_cast<void>(world.destroy_entity(entity));
    }
  }
  g_tests.check(log.releases == 1,
                "a texture released at clear is not released again");
}

} // namespace

/// Runs the emitter runtime checks.
int main() {
  namespace fs = std::filesystem;
  std::error_code ec{};
  const fs::path scratch = fs::current_path(ec) / "engine_particle_emitters_test";
  fs::remove_all(scratch, ec);
  fs::create_directories(scratch, ec);
  {
    std::ofstream file(scratch / "spark.particles", std::ios::binary);
    file << "{\"version\": 1, \"rate\": 16, \"duration\": 1, "
            "\"lifetime\": [100, 100], \"speed\": [1, 2], "
            "\"shape\": \"box\", \"boxSize\": [0, 0, 0]}";
  }
  std::unique_ptr<World> world(new (std::nothrow) World());
  std::unique_ptr<engine::content::AssetCatalog> catalog(
      new (std::nothrow) engine::content::AssetCatalog());
  if (ec || (world == nullptr) || (catalog == nullptr) ||
      !engine::core::initialize_logging() || !engine::core::initialize_vfs() ||
      !engine::core::mount("fx", scratch.string().c_str()) ||
      !register_assets(catalog.get()) || !save_glow_system()) {
    std::fprintf(stderr, "the emitter fixture could not be set up\n");
    return 1;
  }
  check_lifecycle(*world, catalog.get());
  check_commands(*world, catalog.get());
  check_content_replaced(catalog.get());
  check_determinism(catalog.get());
  check_mirrored(*world, catalog.get());
  check_carried(*world, catalog.get(), kGlowRef,
                engine::math::Vec3(1.0F, 1.0F, 1.0F));
  // Sparks keep to the +y axis, which a stretched parent shears no other into.
  check_carried(*world, catalog.get(), kSparkRef,
                engine::math::Vec3(-2.0F, 1.0F, 0.5F));
  check_departures(catalog.get());
  check_draw_list(*world, catalog.get());
  engine::core::shutdown_vfs();
  engine::core::shutdown_logging();
  fs::remove_all(scratch, ec);
  return g_tests.finish("particle_emitters");
}
