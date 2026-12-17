// Pins the editor's Duplicate through its production command: every
// persistent component of the source is copied, the copy is a new entity
// with its own persistent id and a name no other entity holds, a
// duplicated parent brings its children with their parent links pointing
// at the copies (not the originals), the source keeps its own parent, and
// the whole duplication is one undo step that redo restores under the
// same persistent ids. A selection duplicates as one forest, and a
// reference inside the copy (a mesh's scene-capture source) points at the
// copy.

#include <cstdint>
#include <cstdio>
#include <cstring>
#include <memory>
#include <new>

#include "../test_harness.h"
#include "editor_commands.h"
#include "editor_session.h"
#include "engine/editor/command_history.h"
#include "engine/runtime/world.h"

namespace {

using engine::editor::ComponentEditType;
using engine::runtime::Entity;
using engine::runtime::NameComponent;
using engine::runtime::PersistentId;
using engine::runtime::Transform;
using engine::runtime::World;

engine::tests::TestContext g_tests;

void check(bool condition, const char *name) noexcept {
  g_tests.check(condition, name);
}

/// Binds a fresh world to the editor session and restores it after.
struct SessionWorldScope final {
  World *previousWorld = nullptr;

  explicit SessionWorldScope(World *world) noexcept {
    previousWorld = engine::editor::editor_session().world;
    engine::editor::editor_session().world = world;
  }

  ~SessionWorldScope() noexcept {
    engine::editor::editor_session().commandHistory.clear();
    engine::editor::editor_session().world = previousWorld;
  }
};

Entity add_named(World &world, const char *name,
                 const Transform &transform) noexcept {
  const Entity entity = world.create_scene_object(transform);
  if (entity == engine::runtime::kInvalidEntity) {
    return entity;
  }
  NameComponent nameComponent{};
  std::snprintf(nameComponent.name, sizeof(nameComponent.name), "%s", name);
  if (!world.add_name_component(entity, nameComponent)) {
    return engine::runtime::kInvalidEntity;
  }
  return entity;
}

const char *name_of(const World &world, Entity entity) noexcept {
  static NameComponent name{};
  name = NameComponent{};
  static_cast<void>(world.get_name_component(entity, &name));
  return name.name;
}

/// A single entity with a mesh, a rigid body and a collider: every
/// component is copied, the copy is its own entity, and the name is made
/// unique. One undo step removes it; redo brings it back unchanged.
void test_single_entity() noexcept {
  std::unique_ptr<World> world(new (std::nothrow) World());
  if (world == nullptr) {
    g_tests.fail("allocate the world");
    return;
  }
  SessionWorldScope scope(world.get());

  Transform transform{};
  transform.position = engine::math::Vec3(1.0F, 2.0F, 3.0F);
  const Entity source = add_named(*world, "Coin", transform);
  engine::runtime::MeshComponent mesh{};
  mesh.meshAssetId = 0x1234ULL;
  mesh.roughness = 0.25F;
  engine::runtime::RigidBody body{};
  body.inverseMass = 2.0F;
  body.gravityScale = 0.0F;
  body.inertiaAuthored = true;
  engine::runtime::Collider collider{};
  collider.halfExtents = engine::math::Vec3(0.3F, 0.6F, 0.3F);
  check((source != engine::runtime::kInvalidEntity) &&
            world->add_mesh_component(source, mesh) &&
            world->add_rigid_body(source, body) &&
            world->add_collider(source, collider),
        "the source entity is built");

  const std::size_t aliveBefore = world->alive_entity_count();
  const Entity copy = engine::editor::execute_entity_duplicate(source);
  check((copy != engine::runtime::kInvalidEntity) && (copy != source),
        "duplicate returns a new entity");
  check(world->alive_entity_count() == (aliveBefore + 1U),
        "exactly one entity is added");
  check(world->persistent_id(copy) != world->persistent_id(source),
        "the copy has its own persistent id");
  check(std::strcmp(name_of(*world, copy), "Coin (2)") == 0,
        "the copy's name is unique");
  check(std::strcmp(name_of(*world, source), "Coin") == 0,
        "the source keeps its name");

  engine::runtime::MeshComponent copiedMesh{};
  engine::runtime::RigidBody copiedBody{};
  engine::runtime::Collider copiedCollider{};
  Transform copiedTransform{};
  check(world->get_mesh_component(copy, &copiedMesh) &&
            (copiedMesh.meshAssetId == mesh.meshAssetId) &&
            (copiedMesh.roughness == mesh.roughness),
        "the mesh component is copied");
  check(world->get_rigid_body(copy, &copiedBody) &&
            (copiedBody.inverseMass == body.inverseMass) &&
            (copiedBody.gravityScale == body.gravityScale),
        "the rigid body is copied, gravity scale included");
  check(world->get_collider(copy, &copiedCollider) &&
            (copiedCollider.halfExtents.x == collider.halfExtents.x),
        "the collider is copied");
  check(world->get_transform(copy, &copiedTransform) &&
            (copiedTransform.position.x == 1.0F) &&
            (copiedTransform.position.z == 3.0F),
        "the transform is copied");

  auto &history = engine::editor::editor_session().commandHistory;
  const PersistentId copyId = world->persistent_id(copy);
  check(history.can_undo() && history.undo(), "the duplicate undoes");
  check(world->alive_entity_count() == aliveBefore,
        "undo removes the copy");
  check(world->find_entity_by_persistent_id(copyId) ==
            engine::runtime::kInvalidEntity,
        "the copy is gone after undo");
  check(history.redo(), "the duplicate redoes");
  const Entity restored = world->find_entity_by_persistent_id(copyId);
  check(restored != engine::runtime::kInvalidEntity,
        "redo restores the copy under its persistent id");
  check(world->get_mesh_component(restored, &copiedMesh) &&
            (copiedMesh.meshAssetId == mesh.meshAssetId),
        "the restored copy keeps its components");
  check(std::strcmp(name_of(*world, restored), "Coin (2)") == 0,
        "the restored copy keeps its unique name");
}

/// A parent with two children under a grandparent: the copy carries the
/// subtree, the copied children point at the copied parent, the copied
/// root keeps the source's parent, and one undo removes all three.
void test_subtree() noexcept {
  std::unique_ptr<World> world(new (std::nothrow) World());
  if (world == nullptr) {
    g_tests.fail("allocate the world");
    return;
  }
  SessionWorldScope scope(world.get());

  const Entity grandparent = add_named(*world, "Root", Transform{});
  Transform childTransform{};
  childTransform.parentId = world->persistent_id(grandparent);
  const Entity parent = add_named(*world, "Group", childTransform);
  Transform leafTransform{};
  leafTransform.parentId = world->persistent_id(parent);
  const Entity childA = add_named(*world, "Left", leafTransform);
  const Entity childB = add_named(*world, "Right", leafTransform);
  check((grandparent != engine::runtime::kInvalidEntity) &&
            (parent != engine::runtime::kInvalidEntity) &&
            (childA != engine::runtime::kInvalidEntity) &&
            (childB != engine::runtime::kInvalidEntity),
        "the source subtree is built");

  const std::size_t aliveBefore = world->alive_entity_count();
  const Entity copy = engine::editor::execute_entity_duplicate(parent);
  check(copy != engine::runtime::kInvalidEntity, "the subtree duplicates");
  check(world->alive_entity_count() == (aliveBefore + 3U),
        "the parent and both children are copied");

  Transform copiedRoot{};
  check(world->get_transform(copy, &copiedRoot) &&
            (copiedRoot.parentId == world->persistent_id(grandparent)),
        "the copied root keeps the source's parent");

  const PersistentId copyId = world->persistent_id(copy);
  std::size_t copiedChildren = 0U;
  world->for_each_alive([&](Entity candidate) noexcept {
    Transform transform{};
    if (world->get_transform(candidate, &transform) &&
        (transform.parentId == copyId)) {
      ++copiedChildren;
    }
  });
  check(copiedChildren == 2U, "both copied children point at the copy");

  std::size_t sourceChildren = 0U;
  const PersistentId sourceId = world->persistent_id(parent);
  world->for_each_alive([&](Entity candidate) noexcept {
    Transform transform{};
    if (world->get_transform(candidate, &transform) &&
        (transform.parentId == sourceId)) {
      ++sourceChildren;
    }
  });
  check(sourceChildren == 2U, "the source keeps exactly its own children");

  auto &history = engine::editor::editor_session().commandHistory;
  check(history.undo(), "the subtree duplicate undoes");
  check(world->alive_entity_count() == aliveBefore,
        "one undo removes the whole copied subtree");
}

/// Duplicating twice makes two differently named copies, and a name that
/// cannot take a suffix whole is still never a truncated duplicate.
void test_names() noexcept {
  std::unique_ptr<World> world(new (std::nothrow) World());
  if (world == nullptr) {
    g_tests.fail("allocate the world");
    return;
  }
  SessionWorldScope scope(world.get());

  const Entity source = add_named(*world, "Coin", Transform{});
  const Entity first = engine::editor::execute_entity_duplicate(source);
  const Entity second = engine::editor::execute_entity_duplicate(source);
  check((first != engine::runtime::kInvalidEntity) &&
            (second != engine::runtime::kInvalidEntity) &&
            (std::strcmp(name_of(*world, first), "Coin (2)") == 0),
        "the first copy is Coin (2)");
  check(std::strcmp(name_of(*world, second), "Coin (3)") == 0,
        "the second copy is Coin (3)");

  // A name filling the component leaves no room for a suffix: the copy's
  // name is the base cut to fit it, which is a name of its own.
  char longName[NameComponent::kMaxNameLength + 1U] = {};
  for (std::size_t i = 0U; i < NameComponent::kMaxNameLength; ++i) {
    longName[i] = 'x';
  }
  const Entity longSource = add_named(*world, longName, Transform{});
  const Entity longCopy = engine::editor::execute_entity_duplicate(longSource);
  check((longCopy != engine::runtime::kInvalidEntity) &&
            (std::strcmp(name_of(*world, longCopy), longName) != 0),
        "a full-length name's copy is named differently");
  check(std::strcmp(name_of(*world, longSource), longName) == 0,
        "the full-length source keeps its name");
}

/// A dead handle duplicates nothing and records no history.
void test_invalid() noexcept {
  std::unique_ptr<World> world(new (std::nothrow) World());
  if (world == nullptr) {
    g_tests.fail("allocate the world");
    return;
  }
  SessionWorldScope scope(world.get());
  const Entity entity = world->create_scene_object();
  check(world->destroy_entity(entity), "the entity is destroyed");
  const std::size_t aliveBefore = world->alive_entity_count();
  check(engine::editor::execute_entity_duplicate(entity) ==
            engine::runtime::kInvalidEntity,
        "duplicating a dead handle fails");
  check(!engine::editor::editor_session().commandHistory.can_undo(),
        "the failed duplicate records no history");
  check(world->alive_entity_count() == aliveBefore,
        "the failed duplicate creates nothing");
}

/// A selection duplicates as one command: a selected entity whose parent
/// is also selected is copied once, with that parent; each root copy
/// keeps its source's parent; the copies become the selection; and one
/// undo removes every copy.
void test_selection_forest() noexcept {
  std::unique_ptr<World> world(new (std::nothrow) World());
  if (world == nullptr) {
    check(false, "allocate world");
    return;
  }
  SessionWorldScope scope(world.get());
  engine::editor::CommandHistory &history =
      engine::editor::editor_session().commandHistory;
  const Entity parent = add_named(*world, "Parent", Transform{});
  Transform childLocal{};
  childLocal.parentId = world->persistent_id(parent);
  const Entity child = add_named(*world, "Child", childLocal);
  const Entity loner = add_named(*world, "Loner", Transform{});
  engine::editor::select_entity(child, false);
  engine::editor::select_entity(parent, true);
  engine::editor::select_entity(loner, true);
  const std::size_t aliveBefore = world->alive_entity_count();

  check(engine::editor::execute_selection_duplicate(),
        "the selection duplicates");
  check(world->alive_entity_count() == aliveBefore + 3U,
        "parent, child and loner are copied once each");
  check(engine::editor::editor_session().selectedEntityCount == 2U,
        "the two root copies become the selection");
  const Entity parentCopy = world->find_entity_by_name("Parent (2)");
  const Entity lonerCopy = world->find_entity_by_name("Loner (2)");
  check((parentCopy != engine::runtime::kInvalidEntity) &&
            (lonerCopy != engine::runtime::kInvalidEntity) &&
            engine::editor::is_entity_selected(parentCopy) &&
            engine::editor::is_entity_selected(lonerCopy),
        "each root copy is named uniquely and selected");
  std::size_t copiedChildren = 0U;
  world->for_each_alive([&](Entity entity) {
    Transform transform{};
    if (world->get_transform(entity, &transform) &&
        (transform.parentId == world->persistent_id(parentCopy))) {
      ++copiedChildren;
    }
  });
  check(copiedChildren == 1U, "the child copy hangs under the parent copy");

  check(history.undo() && (world->alive_entity_count() == aliveBefore),
        "one undo removes every copy");
}

/// The copy of `rootCopy`'s child named `name`, or kInvalidEntity.
Entity child_named(World &world, Entity rootCopy, const char *name) noexcept {
  Entity found = engine::runtime::kInvalidEntity;
  world.for_each_alive([&](Entity entity) {
    Transform transform{};
    NameComponent childName{};
    if (world.get_transform(entity, &transform) &&
        (transform.parentId == world.persistent_id(rootCopy)) &&
        world.get_name_component(entity, &childName) &&
        (std::strcmp(childName.name, name) == 0)) {
      found = entity;
    }
  });
  return found;
}

std::uint32_t capture_source_of(const World &world, Entity entity) noexcept {
  engine::runtime::MeshComponent mesh{};
  return world.get_mesh_component(entity, &mesh) ? mesh.sceneCaptureSourceId
                                                 : 0U;
}

/// A reference into the duplicated set points at the copy, as Unity's
/// Duplicate remaps references among everything it copies: a mesh that
/// shows a sibling's scene capture shows the copied sibling's, and so does
/// a mesh copied in the same command from outside that subtree. A
/// reference to an entity that is not copied is kept. On base the copied
/// screen still showed the original camera.
void test_internal_reference_remap() noexcept {
  std::unique_ptr<World> world(new (std::nothrow) World());
  if (world == nullptr) {
    check(false, "allocate world");
    return;
  }
  SessionWorldScope scope(world.get());
  const Entity root = add_named(*world, "Monitor", Transform{});
  Transform local{};
  local.parentId = world->persistent_id(root);
  const Entity camera = add_named(*world, "Camera", local);
  const Entity screen = add_named(*world, "Screen", local);
  const Entity outside = add_named(*world, "Outside", Transform{});
  const Entity far = add_named(*world, "Far", Transform{});
  engine::runtime::MeshComponent mesh{};
  mesh.sceneCaptureSourceId = world->persistent_id(camera);
  check(world->add_mesh_component(screen, mesh) &&
            world->add_mesh_component(outside, mesh) &&
            world->add_mesh_component(far, mesh),
        "meshes that show the camera's capture");

  const Entity pair[] = {root, outside};
  engine::editor::EntityDuplicateCommand *command =
      engine::editor::build_entity_duplicate_command(pair, 2U);
  check((command != nullptr) &&
            engine::editor::editor_session().commandHistory.execute(command),
        "the monitor and the outside mesh duplicate");
  const Entity rootCopy = world->find_entity_by_name("Monitor (2)");
  const Entity cameraCopy = child_named(*world, rootCopy, "Camera");
  const Entity screenCopy = child_named(*world, rootCopy, "Screen");
  check((cameraCopy != engine::runtime::kInvalidEntity) &&
            (screenCopy != engine::runtime::kInvalidEntity),
        "the monitor's children are copied under the copy");
  check(capture_source_of(*world, screenCopy) ==
            world->persistent_id(cameraCopy),
        "the copied screen shows the copied camera");
  check(capture_source_of(*world, world->find_entity_by_name("Outside (2)")) ==
            world->persistent_id(cameraCopy),
        "a mesh copied in the same command shows the copied camera too");
  check(capture_source_of(*world, screen) == world->persistent_id(camera),
        "the source screen still shows the source camera");

  // Copied alone, a reference to an entity that is not copied is kept.
  const Entity copyOfFar = engine::editor::execute_entity_duplicate(far);
  check(capture_source_of(*world, copyOfFar) == world->persistent_id(camera),
        "a reference outside the copy is kept");
}

/// The entity a script entity property `name` of `entity` names, as a
/// persistent id; 0 when it has none.
std::uint32_t entity_property_of(const World &world, Entity entity,
                                 const char *name) noexcept {
  engine::runtime::ScriptPropertiesComponent properties{};
  if (!world.get_script_properties(entity, &properties)) {
    return 0U;
  }
  const auto *entry =
      engine::math::script_property_override(properties, 0U, name);
  return (entry != nullptr) ? entry->value.entity : 0U;
}

/// Script entity properties remap like the capture source (#1544): one
/// naming a member of the duplicated subtree names the copy's member, one
/// naming an entity outside it keeps that entity. On base the copy's
/// "target" still named the source's door.
void test_script_reference_remap() noexcept {
  std::unique_ptr<World> world(new (std::nothrow) World());
  if (world == nullptr) {
    check(false, "allocate world");
    return;
  }
  SessionWorldScope scope(world.get());
  const Entity root = add_named(*world, "Switch", Transform{});
  Transform local{};
  local.parentId = world->persistent_id(root);
  const Entity door = add_named(*world, "Door", local);
  const Entity lamp = add_named(*world, "Lamp", Transform{});
  engine::runtime::ScriptPropertiesComponent properties{};
  engine::runtime::ScriptPropertyValue target{};
  target.type = engine::math::ScriptPropertyType::Entity;
  target.entity = world->persistent_id(door);
  engine::runtime::ScriptPropertyValue light = target;
  light.entity = world->persistent_id(lamp);
  check(engine::runtime::script_properties_set(&properties, 0U, "target",
                                               target) &&
            engine::runtime::script_properties_set(&properties, 0U, "light",
                                                   light) &&
            world->add_script_properties(root, properties),
        "the switch names its door and an outside lamp");

  const Entity copy = engine::editor::execute_entity_duplicate(root);
  const Entity doorCopy = child_named(*world, copy, "Door");
  check(doorCopy != engine::runtime::kInvalidEntity, "the door is copied");
  check(entity_property_of(*world, copy, "target") ==
            world->persistent_id(doorCopy),
        "the copy's target names the copied door");
  check(entity_property_of(*world, copy, "light") == world->persistent_id(lamp),
        "a reference outside the copy is kept");
  check(entity_property_of(*world, root, "target") ==
            world->persistent_id(door),
        "the source still names its own door");
}

} // namespace

/// Runs this executable or test program.
int main() {
  test_single_entity();
  test_subtree();
  test_names();
  test_invalid();
  test_selection_forest();
  test_internal_reference_remap();
  test_script_reference_remap();
  return g_tests.finish("editor duplicate entity tests");
}
