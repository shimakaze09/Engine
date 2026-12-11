// Pins the bridge's handle contract through the production table: every
// RuntimeServices operation that names an entity takes the full handle,
// so after the World recycles an index the stale handle is refused by the
// op itself and the index's new occupant is never touched, while the live
// handle keeps working.

#include <cstdio>
#include <memory>
#include <new>

#include "../scripting_component_rows.h"
#include "engine/core/service_locator.h"
#include "engine/runtime/scripting_bridge.h"
#include "engine/runtime/world.h"
#include "engine/scripting/runtime_services.h"
#include "engine/scripting/scripting.h"

namespace {

namespace rt = engine::runtime;
namespace sc = engine::scripting;

int g_failures = 0;

void check(bool condition, const char *name) noexcept {
  if (!condition) {
    std::printf("FAIL: %s\n", name);
    ++g_failures;
  }
}

/// Destroys `first` and creates the entity that takes over its index; the
/// caller asserts the recycle so a stale-handle refusal is never vacuous.
rt::Entity recycle_index(rt::World *world, rt::Entity first) noexcept {
  if (!world->destroy_entity(first)) {
    return rt::kInvalidEntity;
  }
  return world->create_scene_object();
}

void run(rt::World *world, const sc::RuntimeServices *services) noexcept {
  const rt::Entity first = world->create_scene_object();
  check(first != rt::kInvalidEntity, "create first entity");
  rt::Transform transform{};
  transform.position = engine::math::Vec3(1.0F, 2.0F, 3.0F);
  check(engine::tests::write_component_row(services, world, first, "engine::runtime::Transform", transform),
        "live handle adds a transform");
  check(services->is_alive(world, first), "live handle is alive");

  const rt::Entity second = recycle_index(world, first);
  check(second != rt::kInvalidEntity, "create second entity");
  check(second.index == first.index,
        "second entity recycles the first entity's index");
  check(second.generation != first.generation,
        "second entity carries a new generation");

  // Identity and reads.
  check(!services->is_alive(world, first), "stale handle is not alive");
  check(services->persistent_id(world, first) == rt::kInvalidPersistentId,
        "stale handle has no persistent id");
  rt::Transform read{};
  check(!engine::tests::read_component_row(services, world, first, "engine::runtime::Transform", &read),
        "stale handle reads no transform");
  rt::RigidBody body{};
  check(!engine::tests::read_component_row(services, world, first, "engine::runtime::RigidBody", &body),
        "stale handle reads no rigid body");
  rt::ScriptComponent script{};
  check(!engine::tests::read_component_row(services, world, first, "engine::runtime::ScriptComponent", &script),
        "stale handle reads no script component");
  engine::math::CameraComponent camera{};
  check(!engine::tests::read_component_row(services, world, first, "engine::runtime::CameraComponent", &camera),
        "stale handle reads no camera component");
  check(!services->has_begun_play(world, first),
        "stale handle has not begun play");

  // Mutations: none reaches the occupant.
  transform.position = engine::math::Vec3(9.0F, 9.0F, 9.0F);
  check(!engine::tests::write_component_row(services, world, first, "engine::runtime::Transform", transform),
        "stale handle cannot add a transform");
  body.inverseMass = 2.0F;
  check(!engine::tests::write_component_row(services, world, first, "engine::runtime::RigidBody", body),
        "stale handle cannot add a rigid body");
  rt::Collider collider{};
  check(!engine::tests::write_component_row(services, world, first, "engine::runtime::Collider", collider),
        "stale handle cannot add a collider");
  rt::MeshComponent mesh{};
  check(!engine::tests::write_component_row(services, world, first, "engine::runtime::MeshComponent", mesh),
        "stale handle cannot add a mesh component");
  rt::NameComponent name{};
  std::snprintf(name.name, sizeof(name.name), "%s", "ghost");
  check(!engine::tests::write_component_row(services, world, first, "engine::runtime::NameComponent", name),
        "stale handle cannot add a name");
  std::snprintf(script.behaviours[0].scriptPath, sizeof(script.behaviours[0].scriptPath), "%s",
                "assets/scripts/player.lua");
  check(!engine::tests::write_component_row(services, world, first, "engine::runtime::ScriptComponent", script),
        "stale handle cannot add a script component");
  check(!engine::tests::remove_component_row(services, world, first, "engine::runtime::ScriptComponent"),
        "stale handle cannot remove a script component");
  check(!engine::tests::write_component_row(services, world, first, "engine::runtime::CameraComponent", camera),
        "stale handle cannot add a camera component");
  check(!engine::tests::remove_component_row(services, world, first, "engine::runtime::CameraComponent"),
        "stale handle cannot remove a camera component");
  engine::math::SpringArmComponent arm{};
  check(!engine::tests::write_component_row(services, world, first, "engine::runtime::SpringArmComponent", arm),
        "stale handle cannot add a spring arm");
  check(!services->is_sleeping(world, first),
        "stale handle is not a sleeping body");
  services->wake_body(world, first);
  check(services->clone_entity_op(world, first) == rt::kInvalidEntity,
        "stale handle cannot be cloned");
  check(services->add_fixed_joint(world, first, second) == 0U,
        "stale handle cannot anchor a joint");
  check(services->add_distance_joint(world, second, first, 1.0F) == 0U,
        "stale handle cannot be a joint endpoint");
  check(!services->destroy_entity_op(world, first),
        "stale handle cannot destroy the occupant");
  check(world->is_alive(second), "occupant survives the stale destroy");

  // The occupant is untouched by everything above: a scene object always
  // carries a transform, so the stale write is judged by its value.
  rt::Transform occupant{};
  check(world->get_transform(second, &occupant) &&
            (occupant.position.x != 9.0F),
        "occupant's transform is not the stale handle's write");
  check(!world->get_rigid_body(second, &body),
        "occupant gained no rigid body from the stale handle");
  check(!world->get_name_component(second, &name),
        "occupant gained no name from the stale handle");
  check(!world->get_script_component(second, &script),
        "occupant gained no script from the stale handle");

  // The live handle does the same work.
  check(engine::tests::write_component_row(services, world, second, "engine::runtime::Transform", transform),
        "live handle adds a transform");
  check(engine::tests::read_component_row(services, world, second, "engine::runtime::Transform", &read) &&
            (read.position.x == 9.0F),
        "live handle reads its transform");
  check(engine::tests::write_component_row(services, world, second, "engine::runtime::NameComponent", name),
        "live handle adds a name");
  check(services->persistent_id(world, second) != rt::kInvalidPersistentId,
        "live handle has a persistent id");
  const rt::Entity clone = services->clone_entity_op(world, second);
  check(clone != rt::kInvalidEntity, "live handle clones");
  check(services->destroy_entity_op(world, second),
        "live handle destroys its entity");
  check(!services->destroy_entity_op(nullptr, clone),
        "null world is refused");
}

} // namespace

int main() {
  if (!sc::initialize_scripting()) {
    std::printf("FAIL: initialize_scripting\n");
    return 1;
  }
  std::unique_ptr<rt::World> world(new (std::nothrow) rt::World());
  if (world == nullptr) {
    sc::shutdown_scripting();
    return 1;
  }
  engine::core::ServiceLocator locator{};
  rt::bind_scripting_runtime(world.get(), locator);
  const auto *services = locator.get_service<sc::RuntimeServices>();
  if (services == nullptr) {
    std::printf("FAIL: the runtime bound no services table\n");
    rt::unbind_scripting_runtime(locator);
    sc::shutdown_scripting();
    return 1;
  }
  run(world.get(), services);
  rt::unbind_scripting_runtime(locator);
  sc::shutdown_scripting();
  if (g_failures != 0) {
    std::printf("script bridge handle tests: %d failure(s)\n", g_failures);
    return 1;
  }
  return 0;
}
