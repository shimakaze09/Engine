// Verifies the ParticleEmitter runtime (particle_emitters.h) against a
// World and a catalog naming one Particle System asset:
//
// - an enabled emitter that plays on start emits at its entity, and one
//   that does not waits for Play;
// - disabling it, removing it or destroying its entity frees its pool;
// - an asset that names nothing catalogued leaves the emitter empty;
// - Stop lets particles live out their lives and Clear removes them;
// - a World whose content is replaced forgets every emitter;
// - two Worlds stepped alike give the same particles.

#include "../test_harness.h"

#include "engine/content/asset_catalog.h"
#include "engine/core/vfs.h"
#include "engine/runtime/particle_emitters.h"

#include <filesystem>
#include <fstream>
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
const engine::core::AssetRef kSparkRef{
    engine::core::AssetGuid{0x5a5a5a5a5a5a5a5aULL, 0x1111222233334444ULL}, 0U};
const engine::core::AssetRef kMissingRef{
    engine::core::AssetGuid{0x0b0b0b0b0b0b0b0bULL, 0x5555666677778888ULL}, 0U};

bool register_system(engine::content::AssetCatalog *catalog) {
  engine::content::AssetMetadata record{};
  record.assetId = 9001U;
  record.typeTag = engine::content::AssetTypeTag::ParticleSystem;
  record.ref = kSparkRef;
  engine::content::write_metadata_path(&record.filePath, "fx/spark.particles");
  return engine::content::register_asset_metadata(catalog, record);
}

Entity make_emitter(World &world, const engine::core::AssetRef &ref,
                    bool playOnStart) {
  rt::Transform transform{};
  transform.position = engine::math::Vec3(0.0F, 5.0F, 0.0F);
  const Entity entity = world.create_scene_object(transform);
  ParticleEmitterComponent emitter{};
  emitter.systemRef = ref;
  emitter.playOnStart = playOnStart;
  return world.add_particle_emitter(entity, emitter) ? entity
                                                     : rt::kInvalidEntity;
}

void step(ParticleEmitters &emitters, World &world,
          const engine::content::AssetCatalog *catalog, int steps) {
  static_cast<void>(world.update_transforms(0.0F));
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
      !engine::core::initialize_vfs() ||
      !engine::core::mount("fx", scratch.string().c_str()) ||
      !register_system(catalog.get())) {
    std::fprintf(stderr, "the emitter fixture could not be set up\n");
    return 1;
  }
  check_lifecycle(*world, catalog.get());
  check_commands(*world, catalog.get());
  check_content_replaced(catalog.get());
  check_determinism(catalog.get());
  engine::core::shutdown_vfs();
  fs::remove_all(scratch, ec);
  return g_tests.finish("particle_emitters");
}
