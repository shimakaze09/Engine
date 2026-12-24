// Verifies runtime world test behavior for the Engine test suite.

#include <cmath>
#include <cstring>
#include <limits>
#include <memory>
#include <new>
#include <string>
#include <vector>

#include "../physics_step.h"

#include "engine/physics/physics.h"
#include "engine/physics/physics_context.h"
#include "engine/runtime/physics_bridge.h"
#include "engine/runtime/scene_serializer.h"
#include "engine/runtime/world.h"
#include "world_test_hooks.h"

namespace {

/// True when every inverse inertia axis holds exactly `value`.
bool uniform_inertia(const engine::math::Vec3 &inertia, float value) noexcept {
  return (inertia.x == value) && (inertia.y == value) && (inertia.z == value);
}

bool nearly_equal(float lhs, float rhs) {
  return std::fabs(lhs - rhs) <= 0.0001F;
}

int verify_raw_and_scene_object_creation() {
  std::unique_ptr<engine::runtime::World> world(new (std::nothrow)
                                                    engine::runtime::World());
  if (world == nullptr) {
    return 150;
  }

  const engine::runtime::Entity raw = world->create_entity();
  if (raw == engine::runtime::kInvalidEntity) {
    return 151;
  }
  if ((world->get_transform_read_ptr(raw) != nullptr) ||
      (world->get_world_transform_read_ptr(raw) != nullptr)) {
    return 152;
  }

  const engine::runtime::Entity sceneObject = world->create_scene_object();
  if (sceneObject == engine::runtime::kInvalidEntity) {
    return 153;
  }

  engine::runtime::Transform identityLocal{};
  const engine::runtime::WorldTransform *identityWorld =
      world->get_world_transform_read_ptr(sceneObject);
  if (!world->get_transform(sceneObject, &identityLocal) ||
      (identityWorld == nullptr)) {
    return 154;
  }
  if ((identityLocal.position.x != 0.0F) ||
      (identityLocal.position.y != 0.0F) ||
      (identityLocal.position.z != 0.0F) ||
      (identityLocal.rotation.x != 0.0F) ||
      (identityLocal.rotation.y != 0.0F) ||
      (identityLocal.rotation.z != 0.0F) ||
      (identityLocal.rotation.w != 1.0F) || (identityLocal.scale.x != 1.0F) ||
      (identityLocal.scale.y != 1.0F) || (identityLocal.scale.z != 1.0F) ||
      (identityLocal.parentId != engine::runtime::kInvalidPersistentId)) {
    return 155;
  }
  if ((identityWorld->position.x != 0.0F) ||
      (identityWorld->position.y != 0.0F) ||
      (identityWorld->position.z != 0.0F) ||
      (identityWorld->rotation.x != 0.0F) ||
      (identityWorld->rotation.y != 0.0F) ||
      (identityWorld->rotation.z != 0.0F) ||
      (identityWorld->rotation.w != 1.0F) || (identityWorld->scale.x != 1.0F) ||
      (identityWorld->scale.y != 1.0F) || (identityWorld->scale.z != 1.0F)) {
    return 156;
  }

  engine::runtime::Transform configuredLocal{};
  configuredLocal.position = engine::math::Vec3(2.0F, -3.0F, 4.0F);
  configuredLocal.rotation = engine::math::Quat(0.0F, 0.0F, 1.0F, 0.0F);
  configuredLocal.scale = engine::math::Vec3(0.5F, 2.0F, 4.0F);
  constexpr engine::runtime::PersistentId kConfiguredId = 9001U;
  const engine::runtime::Entity configured =
      world->create_scene_object_with_persistent_id(kConfiguredId,
                                                    configuredLocal);
  if ((configured == engine::runtime::kInvalidEntity) ||
      (world->persistent_id(configured) != kConfiguredId) ||
      (world->find_entity_by_persistent_id(kConfiguredId) != configured)) {
    return 157;
  }

  engine::runtime::Transform configuredRead{};
  if (!world->get_transform(configured, &configuredRead)) {
    return 158;
  }
  if ((configuredRead.position.x != 2.0F) ||
      (configuredRead.position.y != -3.0F) ||
      (configuredRead.position.z != 4.0F) ||
      (configuredRead.rotation.x != 0.0F) ||
      (configuredRead.rotation.y != 0.0F) ||
      (configuredRead.rotation.z != 1.0F) ||
      (configuredRead.rotation.w != 0.0F) || (configuredRead.scale.x != 0.5F) ||
      (configuredRead.scale.y != 2.0F) || (configuredRead.scale.z != 4.0F)) {
    return 159;
  }

  if ((world->alive_entity_count() != 3U) || (world->transform_count() != 2U) ||
      (world->world_transform_count() != 2U)) {
    return 160;
  }
  return 0;
}

int verify_parent_trs_propagation_exact() {
  std::unique_ptr<engine::runtime::World> world(new (std::nothrow)
                                                    engine::runtime::World());
  if (world == nullptr) {
    return 170;
  }

  engine::runtime::Transform parentLocal{};
  parentLocal.position = engine::math::Vec3(10.0F, 20.0F, 30.0F);
  parentLocal.rotation = engine::math::Quat(0.0F, 0.0F, 1.0F, 0.0F);
  parentLocal.scale = engine::math::Vec3(2.0F, 3.0F, 4.0F);
  const engine::runtime::Entity parent =
      world->create_scene_object(parentLocal);
  if (parent == engine::runtime::kInvalidEntity) {
    return 171;
  }

  engine::runtime::Transform childLocal{};
  childLocal.position = engine::math::Vec3(1.0F, 2.0F, 3.0F);
  childLocal.rotation = engine::math::Quat(1.0F, 0.0F, 0.0F, 0.0F);
  childLocal.scale = engine::math::Vec3(0.5F, 2.0F, 0.25F);
  childLocal.parentId = world->persistent_id(parent);
  const engine::runtime::Entity child = world->create_scene_object(childLocal);
  if (child == engine::runtime::kInvalidEntity) {
    return 172;
  }

  world->begin_render_prep_phase();
  const engine::runtime::WorldTransform *childWorld =
      world->get_world_transform_read_ptr(child);
  if (childWorld == nullptr) {
    return 173;
  }

  if ((childWorld->position.x != 8.0F) || (childWorld->position.y != 14.0F) ||
      (childWorld->position.z != 42.0F) || (childWorld->rotation.x != 0.0F) ||
      (childWorld->rotation.y != 1.0F) || (childWorld->rotation.z != 0.0F) ||
      (childWorld->rotation.w != 0.0F) || (childWorld->scale.x != 1.0F) ||
      (childWorld->scale.y != 6.0F) || (childWorld->scale.z != 1.0F)) {
    return 174;
  }

  const engine::math::Mat4 &matrix = childWorld->matrix;
  if ((matrix.columns[0].x != -1.0F) || (matrix.columns[0].y != 0.0F) ||
      (matrix.columns[0].z != 0.0F) || (matrix.columns[0].w != 0.0F) ||
      (matrix.columns[1].x != 0.0F) || (matrix.columns[1].y != 6.0F) ||
      (matrix.columns[1].z != 0.0F) || (matrix.columns[1].w != 0.0F) ||
      (matrix.columns[2].x != 0.0F) || (matrix.columns[2].y != 0.0F) ||
      (matrix.columns[2].z != -1.0F) || (matrix.columns[2].w != 0.0F) ||
      (matrix.columns[3].x != 8.0F) || (matrix.columns[3].y != 14.0F) ||
      (matrix.columns[3].z != 42.0F) || (matrix.columns[3].w != 1.0F)) {
    return 175;
  }

  world->begin_render_phase();
  world->end_frame_phase();
  return 0;
}

int verify_persistent_id_index() {
  std::unique_ptr<engine::runtime::World> world(new (std::nothrow)
                                                    engine::runtime::World());
  if (world == nullptr) {
    return 1;
  }

  const engine::runtime::Entity first =
      world->create_entity_with_persistent_id(1001U);
  if (first == engine::runtime::kInvalidEntity) {
    return 2;
  }

  if (world->create_entity_with_persistent_id(1001U) !=
      engine::runtime::kInvalidEntity) {
    return 3;
  }

  if (world->find_entity_by_persistent_id(1001U) != first) {
    return 4;
  }

  if (!world->destroy_entity(first)) {
    return 5;
  }

  if (world->find_entity_by_persistent_id(1001U) !=
      engine::runtime::kInvalidEntity) {
    return 6;
  }

  const engine::runtime::Entity recreated =
      world->create_entity_with_persistent_id(1001U);
  if (recreated == engine::runtime::kInvalidEntity) {
    return 7;
  }

  if (world->persistent_id(recreated) != 1001U) {
    return 8;
  }

  return 0;
}

int verify_hierarchical_transform_propagation() {
  std::unique_ptr<engine::runtime::World> world(new (std::nothrow)
                                                    engine::runtime::World());
  if (world == nullptr) {
    return 20;
  }

  const engine::runtime::Entity parent = world->create_entity();
  const engine::runtime::Entity child = world->create_entity();
  const engine::runtime::Entity sibling = world->create_entity();
  if ((parent == engine::runtime::kInvalidEntity) ||
      (child == engine::runtime::kInvalidEntity) ||
      (sibling == engine::runtime::kInvalidEntity)) {
    return 21;
  }

  engine::runtime::Transform parentTransform{};
  parentTransform.position = engine::math::Vec3(1.0F, 0.0F, 0.0F);
  if (!world->add_transform(parent, parentTransform)) {
    return 22;
  }

  engine::runtime::Transform childTransform{};
  childTransform.position = engine::math::Vec3(0.0F, 2.0F, 0.0F);
  childTransform.parentId = world->persistent_id(parent);
  if (!world->add_transform(child, childTransform)) {
    return 23;
  }

  engine::runtime::Transform siblingTransform{};
  siblingTransform.position = engine::math::Vec3(10.0F, 1.0F, 0.0F);
  if (!world->add_transform(sibling, siblingTransform)) {
    return 24;
  }

  world->begin_render_prep_phase();

  const engine::runtime::WorldTransform *childWorld =
      world->get_world_transform_read_ptr(child);
  const engine::runtime::WorldTransform *siblingWorld =
      world->get_world_transform_read_ptr(sibling);
  if ((childWorld == nullptr) || (siblingWorld == nullptr)) {
    return 25;
  }

  if (!nearly_equal(childWorld->position.x, 1.0F) ||
      !nearly_equal(childWorld->position.y, 2.0F) ||
      !nearly_equal(siblingWorld->position.x, 10.0F)) {
    return 26;
  }

  world->begin_render_phase();
  world->end_frame_phase();

  world->begin_update_phase();
  const auto simTokenA = world->simulation_access_token();
  engine::runtime::Transform *parentWrite =
      world->get_transform_write_ptr(parent, simTokenA);
  if (parentWrite == nullptr) {
    return 27;
  }
  parentWrite->position.x = 3.0F;
  world->commit_update_phase();

  world->begin_render_prep_phase();
  childWorld = world->get_world_transform_read_ptr(child);
  siblingWorld = world->get_world_transform_read_ptr(sibling);
  if ((childWorld == nullptr) || (siblingWorld == nullptr)) {
    return 28;
  }

  if (!nearly_equal(childWorld->position.x, 3.0F) ||
      !nearly_equal(childWorld->position.y, 2.0F) ||
      !nearly_equal(siblingWorld->position.x, 10.0F)) {
    return 29;
  }

  world->begin_render_phase();
  world->end_frame_phase();

  world->begin_update_phase();
  const auto simTokenB = world->simulation_access_token();
  engine::runtime::Transform *childWrite =
      world->get_transform_write_ptr(child, simTokenB);
  if (childWrite == nullptr) {
    return 30;
  }
  childWrite->parentId = engine::runtime::kInvalidPersistentId;
  childWrite->position.x = 5.0F;
  world->commit_update_phase();

  world->begin_render_prep_phase();
  childWorld = world->get_world_transform_read_ptr(child);
  if (childWorld == nullptr) {
    return 31;
  }

  if (!nearly_equal(childWorld->position.x, 5.0F) ||
      !nearly_equal(childWorld->position.y, 2.0F)) {
    return 32;
  }

  world->begin_render_phase();
  world->end_frame_phase();
  return 0;
}

/// #516: erase_persistent_index rebuilds the index from the alive arrays
/// once tombstones pass a quarter of capacity. On base the entity being
/// destroyed was still marked alive during that rebuild, so its id was
/// re-inserted as it was erased and could never be created again; a
/// surviving child's parentId then resolved to whatever next took the index.
/// Every destroy here is followed by re-creating the same id, so whichever
/// destroy triggers the rebuild is checked.
int verify_persistent_index_rebuild_drops_dying_entity() {
  std::unique_ptr<engine::runtime::World> world(new (std::nothrow)
                                                    engine::runtime::World());
  if (world == nullptr) {
    return 240;
  }

  constexpr std::uint32_t kBaseId = 700000U;
  // Create every id first and destroy them all afterwards: with no insert
  // between the erases nothing reclaims a tombstone, so the count passes
  // the capacity / 4 threshold inside the destroy loop and exactly one
  // destroy runs the rebuild. Interleaving create and destroy would let
  // each re-create reclaim the tombstone it just left and never rebuild.
  const std::size_t count =
      (engine::runtime::World::kPersistentIndexCapacity / 4U) + 64U;
  std::vector<engine::runtime::Entity> entities(count);
  for (std::size_t i = 0U; i < count; ++i) {
    entities[i] = world->create_entity_with_persistent_id(
        kBaseId + static_cast<std::uint32_t>(i));
    if (entities[i] == engine::runtime::kInvalidEntity) {
      return 241;
    }
  }
  for (std::size_t i = 0U; i < count; ++i) {
    if (!world->destroy_entity(entities[i])) {
      return 242;
    }
  }
  for (std::size_t i = 0U; i < count; ++i) {
    const engine::runtime::PersistentId id =
        kBaseId + static_cast<std::uint32_t>(i);
    if (world->find_entity_by_persistent_id(id) !=
        engine::runtime::kInvalidEntity) {
      return 243;
    }
    if (world->create_entity_with_persistent_id(id) ==
        engine::runtime::kInvalidEntity) {
      return 244; // the destroyed id is still in the index
    }
  }
  return 0;
}

/// #520: once the kMaxConvexHulls payload slots are taken, a further
/// provenance-hull collider installs without a payload. It must still
/// collide and answer queries — as the axis-aligned box of its half extents,
/// which is what the install-time log promises — rather than vanish from
/// every pair and query as a ghost. Driven through World::add_collider and
/// the production raycast.
int verify_hull_slot_exhaustion_collides_as_box() {
  std::unique_ptr<engine::runtime::World> world(new (std::nothrow)
                                                    engine::runtime::World());
  if (world == nullptr) {
    return 250;
  }

  constexpr std::size_t kCount = engine::physics::kMaxConvexHulls + 1U;
  constexpr float kSpacing = 4.0F;
  engine::runtime::Entity first = engine::runtime::kInvalidEntity;
  engine::runtime::Entity last = engine::runtime::kInvalidEntity;
  for (std::size_t i = 0U; i < kCount; ++i) {
    engine::runtime::Transform transform{};
    transform.position =
        engine::math::Vec3(kSpacing * static_cast<float>(i), 0.0F, 0.0F);
    const engine::runtime::Entity entity =
        world->create_scene_object(transform);
    engine::runtime::Collider collider{};
    collider.shape = engine::runtime::ColliderShape::ConvexHull;
    collider.hullSource = engine::runtime::HullSource::Cylinder;
    collider.halfExtents = engine::math::Vec3(0.5F, 0.5F, 0.5F);
    if ((entity == engine::runtime::kInvalidEntity) ||
        !world->add_collider(entity, collider)) {
      return 251;
    }
    if (i == 0U) {
      first = entity;
    }
    last = entity;
  }
  // Precondition of the case: the first hull got a payload, the one past
  // capacity did not.
  if (!world->has_convex_hull_payload(first) ||
      world->has_convex_hull_payload(last)) {
    return 252;
  }

  world->begin_update_phase();
  world->commit_update_phase();
  world->begin_render_prep_phase();
  world->end_frame_phase();

  engine::runtime::PhysicsRaycastHit hit{};
  const float lastX = kSpacing * static_cast<float>(kCount - 1U);
  if (!engine::runtime::raycast(*world, engine::math::Vec3(lastX, 10.0F, 0.0F),
                                engine::math::Vec3(0.0F, -1.0F, 0.0F), 100.0F,
                                &hit) ||
      (hit.entity != last)) {
    return 253; // the payload-less hull is a ghost to queries
  }
  // The box stands in for the hull exactly: a ray straight down from y=10
  // onto a half extent of 0.5 meets the top face at distance 9.5.
  if (hit.distance != 9.5F) {
    return 254;
  }
  if (!engine::runtime::raycast(*world, engine::math::Vec3(0.0F, 10.0F, 0.0F),
                                engine::math::Vec3(0.0F, -1.0F, 0.0F), 100.0F,
                                &hit) ||
      (hit.entity != first)) {
    return 255;
  }
  return 0;
}

/// Regression for #531: a parent id that names the entity itself, one of
/// its descendants, or closes a loop is refused at add_transform with the
/// destination unchanged, while a parent that does not exist yet (a scene
/// forward reference) still roots the child until it appears.
int verify_transform_cycles_are_rejected() {
  std::unique_ptr<engine::runtime::World> world(new (std::nothrow)
                                                    engine::runtime::World());
  if (world == nullptr) {
    return 40;
  }

  const engine::runtime::Entity first = world->create_entity();
  const engine::runtime::Entity second = world->create_entity();
  const engine::runtime::Entity third = world->create_entity();
  const engine::runtime::Entity fourth = world->create_entity();
  const engine::runtime::Entity fifth = world->create_entity();
  if ((first == engine::runtime::kInvalidEntity) ||
      (second == engine::runtime::kInvalidEntity) ||
      (third == engine::runtime::kInvalidEntity) ||
      (fourth == engine::runtime::kInvalidEntity) ||
      (fifth == engine::runtime::kInvalidEntity)) {
    return 41;
  }

  // Self-parent.
  engine::runtime::Transform transform{};
  transform.parentId = world->persistent_id(first);
  if (world->add_transform(first, transform)) {
    return 42;
  }
  if (world->get_transform_read_ptr(first) != nullptr) {
    return 43; // the refused add must leave nothing behind
  }

  // Two-cycle: first under second is fine, second under first closes it.
  transform.parentId = world->persistent_id(second);
  if (!world->add_transform(first, transform)) {
    return 44;
  }
  transform.parentId = world->persistent_id(first);
  if (world->add_transform(second, transform)) {
    return 45;
  }
  transform.parentId = engine::runtime::kInvalidPersistentId;
  if (!world->add_transform(second, transform)) {
    return 46;
  }

  // N-cycle: second > first > third > fourth, then second under fourth.
  transform.parentId = world->persistent_id(first);
  if (!world->add_transform(third, transform)) {
    return 47;
  }
  transform.parentId = world->persistent_id(third);
  if (!world->add_transform(fourth, transform)) {
    return 48;
  }
  transform.parentId = world->persistent_id(fourth);
  if (world->add_transform(second, transform)) {
    return 49;
  }
  const engine::runtime::Transform *kept = world->get_transform_read_ptr(second);
  if ((kept == nullptr) ||
      (kept->parentId != engine::runtime::kInvalidPersistentId)) {
    return 50; // the refused reparent must keep the previous transform
  }

  // A parent that does not exist yet is a forward reference, not a cycle.
  transform.parentId = 987654321U;
  if (!world->add_transform(fifth, transform)) {
    return 51;
  }

  // With no cycle possible, a cascade destroys exactly the true subtree.
  if (!world->destroy_entity(third)) {
    return 52;
  }
  if (world->is_alive(third) || world->is_alive(fourth) ||
      !world->is_alive(first) || !world->is_alive(second) ||
      !world->is_alive(fifth)) {
    return 53;
  }

  world->begin_render_prep_phase();
  if (world->world_transform_count() != 3U) {
    return 54;
  }
  world->begin_render_phase();
  world->end_frame_phase();
  return 0;
}

// Parented colliders must collide and answer queries at their composed world
// pose, and a body-less attached collider must never integrate (it follows
// its parent through transform propagation).
int verify_physics_follows_transform_hierarchy() {
  std::unique_ptr<engine::runtime::World> world(new (std::nothrow)
                                                    engine::runtime::World());
  if (world == nullptr) {
    return 90;
  }

  const engine::runtime::Entity parent = world->create_entity();
  const engine::runtime::Entity child = world->create_entity();
  const engine::runtime::Entity root = world->create_entity();
  if ((parent == engine::runtime::kInvalidEntity) ||
      (child == engine::runtime::kInvalidEntity) ||
      (root == engine::runtime::kInvalidEntity)) {
    return 91;
  }

  engine::runtime::Transform parentTransform{};
  parentTransform.position = engine::math::Vec3(10.0F, 0.0F, 0.0F);
  if (!world->add_transform(parent, parentTransform)) {
    return 92;
  }

  engine::runtime::Transform childTransform{};
  childTransform.position = engine::math::Vec3(0.0F, 2.0F, 0.0F);
  childTransform.parentId = world->persistent_id(parent);
  if (!world->add_transform(child, childTransform) ||
      !world->add_collider(child, engine::runtime::Collider{})) {
    return 93;
  }

  engine::runtime::Transform rootTransform{};
  rootTransform.position = engine::math::Vec3(20.0F, 0.0F, 0.0F);
  engine::runtime::RigidBody rootBody{};
  rootBody.velocity = engine::math::Vec3(1.0F, 0.0F, 0.0F);
  if (!world->add_transform(root, rootTransform) ||
      !world->add_collider(root, engine::runtime::Collider{}) ||
      !world->add_rigid_body(root, rootBody)) {
    return 94;
  }

  // One frame cycle so the world-transform cache holds the composed poses.
  world->begin_render_prep_phase();
  world->begin_render_phase();
  world->end_frame_phase();

  // Physics transform: the hierarchy-composed world pose.
  engine::physics::PhysicsTransform collisionPose{};
  if (!world->get_physics_transform(child, &collisionPose)) {
    return 95;
  }
  if ((collisionPose.position.x != 10.0F) ||
      (collisionPose.position.y != 2.0F) ||
      (collisionPose.position.z != 0.0F)) {
    return 96;
  }

  // The local transform read stays untouched local space.
  engine::runtime::Transform localPose{};
  if (!world->get_transform(child, &localPose) ||
      (localPose.position.x != 0.0F) || (localPose.position.y != 2.0F)) {
    return 97;
  }

  // A ray down through the child's WORLD position hits it exactly on the
  // top face of its default half-extent-0.5 AABB.
  engine::runtime::PhysicsRaycastHit hit{};
  if (!engine::runtime::raycast(*world, engine::math::Vec3(10.0F, 10.0F, 0.0F),
                                engine::math::Vec3(0.0F, -1.0F, 0.0F), 100.0F,
                                &hit)) {
    return 98;
  }
  if ((hit.entity != child) || (hit.distance != 7.5F) ||
      (hit.point.y != 2.5F)) {
    return 99;
  }

  // A ray down through the child's LOCAL position must miss: the collider
  // lives at the world pose, not the raw local offset.
  engine::runtime::PhysicsRaycastHit localHit{};
  if (engine::runtime::raycast(*world, engine::math::Vec3(0.0F, 10.0F, 0.0F),
                               engine::math::Vec3(0.0F, -1.0F, 0.0F), 100.0F,
                               &localHit)) {
    return 100;
  }

  // Step physics: the body-less attached collider must not integrate, while
  // the root control body advances by exactly velocity.x * dt.
  const float dt = 1.0F / 60.0F;
  world->begin_update_phase();
  if (!engine::tests::step_physics(*world, dt)) {
    world->commit_update_phase();
    return 101;
  }
  world->commit_update_phase();

  engine::runtime::Transform childAfter{};
  if (!world->get_transform(child, &childAfter) ||
      (childAfter.position.x != 0.0F) || (childAfter.position.y != 2.0F) ||
      (childAfter.position.z != 0.0F)) {
    return 102;
  }

  engine::runtime::Transform rootAfter{};
  if (!world->get_transform(root, &rootAfter) ||
      (rootAfter.position.x != 20.0F + (1.0F * dt))) {
    return 103;
  }

  return 0;
}

// Destroying a parent must take its whole transform subtree with it; an
// unrelated sibling hierarchy survives untouched.
int verify_cascade_destroy_subtree() {
  std::unique_ptr<engine::runtime::World> world(new (std::nothrow)
                                                    engine::runtime::World());
  if (world == nullptr) {
    return 110;
  }

  const engine::runtime::Entity parent = world->create_scene_object();
  engine::runtime::Transform childTransform{};
  childTransform.parentId = world->persistent_id(parent);
  const engine::runtime::Entity child =
      world->create_scene_object(childTransform);
  engine::runtime::Transform grandchildTransform{};
  grandchildTransform.parentId = world->persistent_id(child);
  const engine::runtime::Entity grandchild =
      world->create_scene_object(grandchildTransform);
  const engine::runtime::Entity bystander = world->create_scene_object();
  engine::runtime::Transform bystanderChildTransform{};
  bystanderChildTransform.parentId = world->persistent_id(bystander);
  const engine::runtime::Entity bystanderChild =
      world->create_scene_object(bystanderChildTransform);

  if ((parent == engine::runtime::kInvalidEntity) ||
      (child == engine::runtime::kInvalidEntity) ||
      (grandchild == engine::runtime::kInvalidEntity) ||
      (bystander == engine::runtime::kInvalidEntity) ||
      (bystanderChild == engine::runtime::kInvalidEntity)) {
    return 111;
  }

  if (!world->destroy_entity(parent)) {
    return 112;
  }

  if (world->is_alive(parent) || world->is_alive(child) ||
      world->is_alive(grandchild)) {
    return 113;
  }
  if (!world->is_alive(bystander) || !world->is_alive(bystanderChild)) {
    return 114;
  }
  if (world->alive_entity_count() != 2U) {
    return 115;
  }

  return 0;
}

int verify_persistent_index_tombstones() {
  std::unique_ptr<engine::runtime::World> world(new (std::nothrow)
                                                    engine::runtime::World());
  if (world == nullptr) {
    return 80;
  }

  constexpr std::uint32_t kBaseId = 10000U;
  constexpr std::size_t kEntityCount = 256U;
  engine::runtime::Entity entities[kEntityCount]{};

  for (std::size_t i = 0U; i < kEntityCount; ++i) {
    const engine::runtime::PersistentId id =
        kBaseId + static_cast<std::uint32_t>(i * 17U);
    entities[i] = world->create_entity_with_persistent_id(id);
    if (entities[i] == engine::runtime::kInvalidEntity) {
      return 81;
    }
  }

  for (std::size_t i = 0U; i < kEntityCount; i += 2U) {
    if (!world->destroy_entity(entities[i])) {
      return 82;
    }
  }

  for (std::size_t i = 1U; i < kEntityCount; i += 2U) {
    const engine::runtime::PersistentId id =
        kBaseId + static_cast<std::uint32_t>(i * 17U);
    if (world->find_entity_by_persistent_id(id) != entities[i]) {
      return 83;
    }
  }

  for (std::size_t i = 0U; i < kEntityCount; i += 2U) {
    const engine::runtime::PersistentId id =
        kBaseId + static_cast<std::uint32_t>(i * 17U);
    if (world->find_entity_by_persistent_id(id) !=
        engine::runtime::kInvalidEntity) {
      return 84;
    }
  }

  for (std::size_t i = 0U; i < kEntityCount; i += 2U) {
    const engine::runtime::PersistentId replacementId =
        kBaseId + 500000U + static_cast<std::uint32_t>(i * 31U);
    const engine::runtime::Entity entity =
        world->create_entity_with_persistent_id(replacementId);
    if (entity == engine::runtime::kInvalidEntity) {
      return 85;
    }

    if (world->find_entity_by_persistent_id(replacementId) != entity) {
      return 86;
    }
  }

  return 0;
}

/// for_each_alive must visit every entity that was alive when the walk
/// started even when the callback destroys entities: the loop bound is a
/// snapshot, not the live alive count.
int verify_for_each_alive_visits_all_while_destroying() {
  std::unique_ptr<engine::runtime::World> world(new (std::nothrow)
                                                    engine::runtime::World());
  if (world == nullptr) {
    return 340;
  }

  constexpr std::size_t kEntityCount = 16U;
  for (std::size_t i = 0U; i < kEntityCount; ++i) {
    if (world->create_scene_object() == engine::runtime::kInvalidEntity) {
      return 341;
    }
  }
  if (world->alive_entity_count() != kEntityCount) {
    return 342;
  }

  std::size_t visited = 0U;
  std::size_t destroyed = 0U;
  world->for_each_alive([&](engine::runtime::Entity entity) noexcept {
    ++visited;
    if (world->destroy_entity(entity)) {
      ++destroyed;
    }
  });

  if (visited != kEntityCount) {
    return 343;
  }
  if (destroyed != kEntityCount) {
    return 344;
  }
  if (world->alive_entity_count() != 0U) {
    return 345;
  }
  return 0;
}

int verify_variadic_for_each() {
  std::unique_ptr<engine::runtime::World> world(new (std::nothrow)
                                                    engine::runtime::World());
  if (world == nullptr) {
    return 100;
  }

  const engine::runtime::Entity e1 = world->create_entity();
  const engine::runtime::Entity e2 = world->create_entity();
  const engine::runtime::Entity e3 = world->create_entity();
  if ((e1 == engine::runtime::kInvalidEntity) ||
      (e2 == engine::runtime::kInvalidEntity) ||
      (e3 == engine::runtime::kInvalidEntity)) {
    return 101;
  }

  // e1: Transform + RigidBody + Collider
  engine::runtime::Transform t1{};
  t1.position = engine::math::Vec3(1.0F, 0.0F, 0.0F);
  if (!world->add_transform(e1, t1)) {
    return 102;
  }

  engine::runtime::RigidBody rb1{};
  rb1.inverseMass = 1.0F;
  if (!world->add_rigid_body(e1, rb1)) {
    return 103;
  }

  engine::runtime::Collider col1{};
  col1.halfExtents = engine::math::Vec3(0.5F, 0.5F, 0.5F);
  if (!world->add_collider(e1, col1)) {
    return 104;
  }

  // e2: Transform + RigidBody (no Collider)
  engine::runtime::Transform t2{};
  t2.position = engine::math::Vec3(2.0F, 0.0F, 0.0F);
  if (!world->add_transform(e2, t2)) {
    return 105;
  }

  engine::runtime::RigidBody rb2{};
  rb2.inverseMass = 0.5F;
  if (!world->add_rigid_body(e2, rb2)) {
    return 106;
  }

  // e3: Transform only
  engine::runtime::Transform t3{};
  t3.position = engine::math::Vec3(3.0F, 0.0F, 0.0F);
  if (!world->add_transform(e3, t3)) {
    return 107;
  }

  // 3-component query: only e1 has Transform + RigidBody + Collider.
  int tripleCount = 0;
  engine::runtime::Entity tripleEntity{};
  world->for_each<engine::runtime::Transform, engine::runtime::RigidBody,
                  engine::runtime::Collider>(
      [&](engine::runtime::Entity entity, const engine::runtime::Transform &,
          const engine::runtime::RigidBody &,
          const engine::runtime::Collider &) noexcept {
        ++tripleCount;
        tripleEntity = entity;
      });

  if ((tripleCount != 1) || (tripleEntity.index != e1.index)) {
    return 108;
  }

  // 2-component query: e1 and e2 have Transform + RigidBody.
  int pairCount = 0;
  world->for_each<engine::runtime::Transform, engine::runtime::RigidBody>(
      [&](engine::runtime::Entity, const engine::runtime::Transform &,
          const engine::runtime::RigidBody &) noexcept { ++pairCount; });

  if (pairCount != 2) {
    return 109;
  }

  // Single-component query: all 3 have Transform.
  int singleCount = 0;
  world->for_each<engine::runtime::Transform>(
      [&](engine::runtime::Entity,
          const engine::runtime::Transform &) noexcept { ++singleCount; });

  if (singleCount != 3) {
    return 110;
  }

  return 0;
}

/// Verifies begin_play_pending_count tracks create/mark/destroy exactly.
int verify_begin_play_pending_count() {
  std::unique_ptr<engine::runtime::World> world(new (std::nothrow)
                                                    engine::runtime::World());
  if (world == nullptr) {
    return 120;
  }

  if (world->begin_play_pending_count() != 0U) {
    return 121;
  }

  const engine::runtime::Entity first = world->create_entity();
  const engine::runtime::Entity second = world->create_entity();
  if ((first == engine::runtime::kInvalidEntity) ||
      (second == engine::runtime::kInvalidEntity)) {
    return 122;
  }
  if (world->begin_play_pending_count() != 2U) {
    return 123;
  }

  world->mark_begin_play_done(first);
  if (world->begin_play_pending_count() != 1U) {
    return 124;
  }

  // Marking twice must not double-decrement.
  world->mark_begin_play_done(first);
  if (world->begin_play_pending_count() != 1U) {
    return 125;
  }

  // Destroying an entity that never fired begin_play clears its pending slot.
  if (!world->destroy_entity(second)) {
    return 126;
  }
  if (world->begin_play_pending_count() != 0U) {
    return 127;
  }

  // A recycled index starts pending again.
  const engine::runtime::Entity third = world->create_entity();
  if (third == engine::runtime::kInvalidEntity) {
    return 128;
  }
  if (world->begin_play_pending_count() != 1U) {
    return 129;
  }

  return 0;
}

/// Verifies destruction removes scripts from dense component iteration.
int verify_destroy_removes_script_component() {
  std::unique_ptr<engine::runtime::World> world(new (std::nothrow)
                                                    engine::runtime::World());
  if (world == nullptr) {
    return 140;
  }

  const engine::runtime::Entity entity = world->create_entity();
  if (entity == engine::runtime::kInvalidEntity) {
    return 141;
  }

  engine::runtime::ScriptComponent script{};
  script.behaviours[0].scriptPath[0] = 'x';
  script.behaviours[0].scriptPath[1] = '\0';
  if (!world->add_script_component(entity, script)) {
    return 142;
  }

  std::size_t scriptCount = 0U;
  world->for_each<engine::runtime::ScriptComponent>(
      [&scriptCount](engine::runtime::Entity,
                     const engine::runtime::ScriptComponent &) noexcept {
        ++scriptCount;
      });
  if (scriptCount != 1U) {
    return 143;
  }

  if (!world->destroy_entity(entity)) {
    return 144;
  }

  scriptCount = 0U;
  world->for_each<engine::runtime::ScriptComponent>(
      [&scriptCount](engine::runtime::Entity,
                     const engine::runtime::ScriptComponent &) noexcept {
        ++scriptCount;
      });
  if (scriptCount != 0U) {
    return 145;
  }

  return 0;
}

/// EXPECTATION (#418 item 2): script and animation-controller paths are
/// identities, so a path array filled past kMaxPathLength (no terminator
/// inside the fixed capacity) is refused with no component added, while a
/// path of exactly kMaxPathLength characters is stored whole.
int verify_identity_paths_refuse_overflow() {
  using namespace engine::runtime;
  std::unique_ptr<World> world(new (std::nothrow) World());
  if (world == nullptr) {
    return 160;
  }
  const Entity entity = world->create_entity();
  if (entity == kInvalidEntity) {
    return 161;
  }

  ScriptComponent overlongScript{};
  std::memset(overlongScript.behaviours[0].scriptPath, 'p', sizeof(overlongScript.behaviours[0].scriptPath));
  if (world->add_script_component(entity, overlongScript) ||
      (world->get_script_component_ptr(entity) != nullptr)) {
    return 162;
  }
  ScriptComponent boundScript{};
  std::memset(boundScript.behaviours[0].scriptPath, 'p', ScriptComponent::kMaxPathLength);
  if (!world->add_script_component(entity, boundScript)) {
    return 163;
  }
  const ScriptComponent *storedScript = world->get_script_component_ptr(entity);
  if ((storedScript == nullptr) ||
      (std::strcmp(storedScript->behaviours[0].scriptPath, boundScript.behaviours[0].scriptPath) != 0)) {
    return 164;
  }

  AnimationComponent overlongAnim{};
  std::memset(overlongAnim.controllerPath, 'c',
              sizeof(overlongAnim.controllerPath));
  if (world->add_animation_component(entity, overlongAnim) ||
      (world->get_animation_component_ptr(entity) != nullptr)) {
    return 165;
  }
  AnimationComponent boundAnim{};
  std::memset(boundAnim.controllerPath, 'c', AnimationComponent::kMaxPathLength);
  if (!world->add_animation_component(entity, boundAnim)) {
    return 166;
  }
  const AnimationComponent *storedAnim =
      world->get_animation_component_ptr(entity);
  if ((storedAnim == nullptr) ||
      (std::strcmp(storedAnim->controllerPath, boundAnim.controllerPath) !=
       0)) {
    return 167;
  }
  return 0;
}

/// A stored rotation is a unit quaternion: one clearly off unit length is
/// normalized, a zero one refused with the transform unchanged, and one
/// within rounding of a hand-typed value kept bit for bit.
int verify_transform_rotation_ingress() {
  using namespace engine::runtime;
  std::unique_ptr<World> world(new (std::nothrow) World());
  if (world == nullptr) {
    return 1300;
  }
  const Entity entity = world->create_entity();
  Transform transform{};
  transform.rotation = engine::math::Quat(0.0F, 0.0F, 0.0F, 0.5F);
  Transform stored{};
  if (!world->add_transform(entity, transform) ||
      !world->get_transform(entity, &stored) || (stored.rotation.w != 1.0F) ||
      (stored.rotation.x != 0.0F)) {
    return 1301;
  }
  Transform zero{};
  zero.rotation = engine::math::Quat(0.0F, 0.0F, 0.0F, 0.0F);
  zero.position = engine::math::Vec3(9.0F, 0.0F, 0.0F);
  if (world->add_transform(entity, zero) ||
      !world->get_transform(entity, &stored) || (stored.position.x != 0.0F)) {
    return 1302;
  }
  Transform typed{};
  typed.rotation = engine::math::Quat(0.0F, 0.707F, 0.0F, 0.707F);
  if (!world->add_transform(entity, typed) ||
      !world->get_transform(entity, &stored) || (stored.rotation.y != 0.707F) ||
      (stored.rotation.w != 0.707F)) {
    return 1303;
  }
  return 0;
}

/// EXPECTATION (audit H-06): component and gravity ingress rejects
/// non-finite, non-positive-extent, and negative-mass/material values with
/// the destination unchanged, while valid values keep being accepted.
int verify_physics_ingress_validation() {
  using namespace engine::runtime;
  constexpr float kNaN = std::numeric_limits<float>::quiet_NaN();
  constexpr float kInf = std::numeric_limits<float>::infinity();

  std::unique_ptr<World> world(new (std::nothrow) World());
  if (world == nullptr) {
    return 900;
  }
  const Entity entity = world->create_entity();
  if (entity == kInvalidEntity) {
    return 901;
  }

  Transform badTransform{};
  badTransform.position.x = kNaN;
  if (world->add_transform(entity, badTransform)) {
    return 902;
  }
  Transform probe{};
  if (world->get_transform(entity, &probe)) {
    return 903;
  }
  Transform goodTransform{};
  if (!world->add_transform(entity, goodTransform)) {
    return 904;
  }

  RigidBody badBody{};
  badBody.velocity.y = kInf;
  if (world->add_rigid_body(entity, badBody)) {
    return 905;
  }
  badBody = RigidBody{};
  badBody.inverseMass = -1.0F;
  if (world->add_rigid_body(entity, badBody)) {
    return 906;
  }
  RigidBody goodBody{};
  goodBody.inverseMass = 0.0F;
  goodBody.inverseInertia =
      engine::math::Vec3(0.0F, 0.0F, 0.0F);
  goodBody.inertiaAuthored = true;
  if (!world->add_rigid_body(entity, goodBody)) {
    return 907;
  }

  Collider badCollider{};
  badCollider.halfExtents.z = kNaN;
  if (world->add_collider(entity, badCollider)) {
    return 908;
  }
  badCollider = Collider{};
  badCollider.halfExtents.y = 0.0F;
  if (world->add_collider(entity, badCollider)) {
    return 909;
  }
  badCollider = Collider{};
  badCollider.restitution = -0.5F;
  if (world->add_collider(entity, badCollider)) {
    return 910;
  }
  Collider probeCollider{};
  if (world->get_collider(entity, &probeCollider)) {
    return 911;
  }
  if (!world->add_collider(entity, Collider{})) {
    return 912;
  }

  set_gravity(*world, 0.5F, -5.0F, 0.0F);
  set_gravity(*world, kNaN, 0.0F, 0.0F);
  float gx = 0.0F;
  float gy = 0.0F;
  float gz = 0.0F;
  if (!get_gravity(*world, &gx, &gy, &gz) || (gx != 0.5F) || (gy != -5.0F) ||
      (gz != 0.0F)) {
    return 913;
  }

  // Audit M-21/X-1: NaN opacity fails the `opacity < 1` transparency test
  // and reaches the sort key's float-to-uint16_t depth conversion, which is
  // undefined behavior, so mesh material factors validate and clamp too.
  engine::runtime::MeshComponent badMesh{};
  badMesh.opacity = kNaN;
  if (world->add_mesh_component(entity, badMesh)) {
    return 914;
  }
  badMesh = engine::runtime::MeshComponent{};
  badMesh.roughness = kInf;
  if (world->add_mesh_component(entity, badMesh)) {
    return 915;
  }
  badMesh = engine::runtime::MeshComponent{};
  badMesh.albedo.x = kNaN;
  if (world->add_mesh_component(entity, badMesh)) {
    return 916;
  }
  engine::runtime::MeshComponent probeMesh{};
  if (world->get_mesh_component(entity, &probeMesh)) {
    return 917;
  }

  engine::runtime::MeshComponent outOfRange{};
  outOfRange.opacity = 4.0F;
  outOfRange.roughness = -2.0F;
  outOfRange.metallic = 8.0F;
  outOfRange.albedo = engine::math::Vec3(-1.0F, 3.0F, 0.5F);
  if (!world->add_mesh_component(entity, outOfRange)) {
    return 918;
  }
  engine::runtime::MeshComponent storedMesh{};
  if (!world->get_mesh_component(entity, &storedMesh)) {
    return 919;
  }
  if ((storedMesh.opacity != 1.0F) || (storedMesh.roughness != 0.0F) ||
      (storedMesh.metallic != 1.0F) || (storedMesh.albedo.x != 0.0F) ||
      (storedMesh.albedo.y != 1.0F) || (storedMesh.albedo.z != 0.5F)) {
    return 920;
  }

  return 0;
}

/// EXPECTATION (audit P-5, H-06 remainder): finite but out-of-envelope
/// material and velocity values are accepted with a clamp instead of a
/// silent pass-through: restitution clamps to 1 (max-combined and
/// multiplied into approach speed, so e > 1 injects energy per bounce),
/// dynamic friction clamps down to static (sliding force must not exceed
/// the stick threshold), inverse inertia clamps to kMaxInverseInertia,
/// and linear/angular velocity clamp to kMaxLinearSpeed/kMaxAngularSpeed
/// both at ingress and after integration. Clamp factors in the cases
/// below are exactly representable (0.5), so stored values are asserted
/// exactly; boundary values at the caps must pass through unchanged.
int verify_physics_ingress_clamps() {
  using namespace engine::runtime;

  std::unique_ptr<World> world(new (std::nothrow) World());
  if (world == nullptr) {
    return 920;
  }

  const Entity entity = world->create_entity();
  Transform transform{};
  if ((entity == kInvalidEntity) || !world->add_transform(entity, transform)) {
    return 921;
  }

  Collider hotCollider{};
  hotCollider.restitution = 1.5F;
  hotCollider.staticFriction = 0.2F;
  hotCollider.dynamicFriction = 0.9F;
  Collider stored{};
  if (!world->add_collider(entity, hotCollider) ||
      !world->get_collider(entity, &stored) || (stored.restitution != 1.0F) ||
      (stored.dynamicFriction != 0.2F) || (stored.staticFriction != 0.2F)) {
    return 922;
  }
  if (!world->remove_collider(entity)) {
    return 923;
  }

  Collider boundaryCollider{};
  boundaryCollider.restitution = 1.0F;
  boundaryCollider.staticFriction = 0.5F;
  boundaryCollider.dynamicFriction = 0.5F;
  if (!world->add_collider(entity, boundaryCollider) ||
      !world->get_collider(entity, &stored) || (stored.restitution != 1.0F) ||
      (stored.dynamicFriction != 0.5F)) {
    return 924;
  }

  RigidBody hotBody{};
  hotBody.inverseMass = 1.0F;
  hotBody.inverseInertia =
      engine::math::Vec3(1.0e6F, 1.0e6F, 1.0e6F);
  hotBody.inertiaAuthored = true;
  hotBody.velocity = engine::math::Vec3(600.0F, 800.0F, 0.0F);
  hotBody.angularVelocity = engine::math::Vec3(0.0F, 24.0F, 0.0F);
  RigidBody storedBody{};
  if (!world->add_rigid_body(entity, hotBody) ||
      !world->get_rigid_body(entity, &storedBody) ||
      !uniform_inertia(storedBody.inverseInertia,
                       engine::physics::kMaxInverseInertia) ||
      (storedBody.velocity.x != 300.0F) || (storedBody.velocity.y != 400.0F) ||
      (storedBody.velocity.z != 0.0F) ||
      (storedBody.angularVelocity.y != 12.0F)) {
    return 925;
  }
  if (!world->remove_rigid_body(entity)) {
    return 926;
  }

  RigidBody boundaryBody{};
  boundaryBody.inverseMass = 1.0F;
  boundaryBody.inverseInertia =
      engine::math::Vec3(engine::physics::kMaxInverseInertia, engine::physics::kMaxInverseInertia, engine::physics::kMaxInverseInertia);
  boundaryBody.inertiaAuthored = true;
  boundaryBody.velocity =
      engine::math::Vec3(0.0F, 0.0F, engine::physics::kMaxLinearSpeed);
  if (!world->add_rigid_body(entity, boundaryBody) ||
      !world->get_rigid_body(entity, &storedBody) ||
      (storedBody.velocity.z != engine::physics::kMaxLinearSpeed) ||
      !uniform_inertia(storedBody.inverseInertia,
                       engine::physics::kMaxInverseInertia)) {
    return 927;
  }

  set_gravity(*world, 0.0F, 0.0F, 0.0F);
  {
    RigidBody *live = world->get_rigid_body_ptr(entity);
    if (live == nullptr) {
      return 928;
    }
    live->velocity = engine::math::Vec3(0.0F, 0.0F, 0.0F);
    live->acceleration = engine::math::Vec3(0.0F, 0.0F, 60000.0F);
  }
  world->begin_update_phase();
  if (!engine::tests::step_physics(*world, 1.0F / 60.0F)) {
    return 929;
  }
  world->commit_update_phase();
  world->begin_render_prep_phase();
  world->end_frame_phase();
  if (!world->get_rigid_body(entity, &storedBody) ||
      (storedBody.velocity.z != engine::physics::kMaxLinearSpeed)) {
    return 930;
  }

  return 0;
}

} // namespace

/// Runs this executable or test program.
/// EXPECTATION (audit H-18): reset_world is a full destructive reset in
/// any phase — called mid-Simulation it destroys every entity
/// immediately (the old path deferred them, leaving live components over
/// cleared managers and a reset controller registry) and drops the
/// pending deferred-destroy queue so completing the frame cannot fire a
/// stale destroy into replacement content, which stays creatable.
int verify_reset_world_phase_independent() {
  std::unique_ptr<engine::runtime::World> world(new (std::nothrow)
                                                    engine::runtime::World());
  if (world == nullptr) {
    return 950;
  }
  world->end_frame_phase();

  const auto first = world->create_scene_object();
  const auto second = world->create_scene_object();
  const auto third = world->create_scene_object();
  if ((first == engine::runtime::kInvalidEntity) ||
      (second == engine::runtime::kInvalidEntity) ||
      (third == engine::runtime::kInvalidEntity)) {
    return 951;
  }

  world->begin_update_phase();
  // Queues a deferred destroy; the entity must stay alive until a flush.
  if (!world->destroy_entity(first) || !world->is_alive(first)) {
    return 952;
  }

  engine::runtime::reset_world(*world);
  if (world->alive_entity_count() != 0U) {
    return 953;
  }
  if (world->is_alive(first) || world->is_alive(second) ||
      world->is_alive(third)) {
    return 954;
  }

  world->commit_update_phase();
  world->begin_render_prep_phase();
  world->begin_render_phase();
  world->end_frame_phase();
  if (world->alive_entity_count() != 0U) {
    return 955;
  }

  const auto replacement = world->create_scene_object();
  if ((replacement == engine::runtime::kInvalidEntity) ||
      (world->alive_entity_count() != 1U)) {
    return 956;
  }
  return 0;
}

/// EXPECTATION (#517): subtree operations cost the subtree, not the world.
/// In a world of many unrelated roots, destroying one root with K
/// descendants, enumerating a subtree, listing an entity's children and
/// queuing a deferred subtree destroy each touch O(K) hierarchy nodes as
/// counted by the World's own visit counter; and the cascade still
/// destroys exactly the subtree.
int verify_subtree_operations_cost_the_subtree() {
  using namespace engine::runtime;
  std::unique_ptr<World> world(new (std::nothrow) World());
  if (world == nullptr) {
    return 260;
  }
  constexpr std::size_t kBystanders = 4096U;
  constexpr std::size_t kChildren = 32U;
  constexpr std::size_t kGrandchildren = 2U; // per child
  constexpr std::size_t kSubtree = kChildren * (1U + kGrandchildren);
  for (std::size_t i = 0U; i < kBystanders; ++i) {
    if (world->create_scene_object() == kInvalidEntity) {
      return 261;
    }
  }
  const Entity root = world->create_scene_object();
  const Entity other = world->create_scene_object();
  if ((root == kInvalidEntity) || (other == kInvalidEntity)) {
    return 262;
  }
  for (std::size_t c = 0U; c < kChildren; ++c) {
    Transform childT{};
    childT.parentId = world->persistent_id(root);
    const Entity child = world->create_scene_object(childT);
    if (child == kInvalidEntity) {
      return 263;
    }
    for (std::size_t g = 0U; g < kGrandchildren; ++g) {
      Transform grandT{};
      grandT.parentId = world->persistent_id(child);
      if (world->create_scene_object(grandT) == kInvalidEntity) {
        return 264;
      }
    }
  }
  Transform otherChildT{};
  otherChildT.parentId = world->persistent_id(other);
  if (world->create_scene_object(otherChildT) == kInvalidEntity) {
    return 265;
  }
  // One propagation settles the child index the way a frame would.
  world->begin_render_prep_phase();
  world->end_frame_phase();
  const std::size_t aliveBefore = world->alive_entity_count();

  // Budget: every hierarchy node of the subtree may be touched a few
  // times (marking, per-node unlink, sibling steps); the world has 4096+
  // unrelated transforms that must never be scanned.
  constexpr std::uint64_t kBudget = 6U * kSubtree + 64U;

  std::uint64_t before =
      engine::runtime::WorldTestAccess::hierarchy_visits(*world);
  std::size_t members = 0U;
  world->for_each_subtree_member(root,
                                 [&members](Entity) noexcept { ++members; });
  std::uint64_t visits =
      engine::runtime::WorldTestAccess::hierarchy_visits(*world) - before;
  if ((members != kSubtree + 1U) || (visits > kBudget)) {
    std::fprintf(stderr,
                 "FAIL: subtree enumeration visited %llu nodes for %zu "
                 "members (budget %llu)\n",
                 static_cast<unsigned long long>(visits), members,
                 static_cast<unsigned long long>(kBudget));
    return 266;
  }

  before = engine::runtime::WorldTestAccess::hierarchy_visits(*world);
  std::size_t children = 0U;
  world->for_each_child(root, [&children](Entity) noexcept { ++children; });
  visits = engine::runtime::WorldTestAccess::hierarchy_visits(*world) - before;
  if ((children != kChildren) || (visits > kChildren)) {
    std::fprintf(stderr, "FAIL: child listing visited %llu nodes for %zu\n",
                 static_cast<unsigned long long>(visits), children);
    return 267;
  }

  // Deferred queue during Simulation: the subtree is queued in O(K).
  world->begin_update_phase();
  before = engine::runtime::WorldTestAccess::hierarchy_visits(*world);
  if (!world->destroy_entity(root)) {
    return 268;
  }
  visits = engine::runtime::WorldTestAccess::hierarchy_visits(*world) - before;
  if ((world->pending_destroy_count() != kSubtree + 1U) || (visits > kBudget)) {
    std::fprintf(stderr,
                 "FAIL: deferred subtree destroy visited %llu nodes, queued "
                 "%zu\n",
                 static_cast<unsigned long long>(visits),
                 world->pending_destroy_count());
    return 269;
  }
  // Re-queuing a queued entity is O(1) and a no-op.
  if (!world->destroy_entity(root) ||
      (world->pending_destroy_count() != kSubtree + 1U)) {
    return 270;
  }
  world->begin_transform_phase();
  world->end_frame_phase();
  // The flush (EndPlay) tears the subtree down in O(K).
  before = engine::runtime::WorldTestAccess::hierarchy_visits(*world);
  world->begin_end_play_phase();
  world->end_end_play_phase();
  visits = engine::runtime::WorldTestAccess::hierarchy_visits(*world) - before;
  if ((world->alive_entity_count() != aliveBefore - kSubtree - 1U) ||
      world->is_alive(root) || !world->is_alive(other) || (visits > kBudget)) {
    std::fprintf(stderr,
                 "FAIL: flushed cascade visited %llu nodes; alive %zu of "
                 "%zu\n",
                 static_cast<unsigned long long>(visits),
                 world->alive_entity_count(), aliveBefore);
    return 271;
  }

  // Immediate destroy of the other root and its child, after the index
  // was maintained incrementally through the flush: still O(K).
  before = engine::runtime::WorldTestAccess::hierarchy_visits(*world);
  if (!world->destroy_entity(other)) {
    return 272;
  }
  visits = engine::runtime::WorldTestAccess::hierarchy_visits(*world) - before;
  if ((visits > 32U) || (world->alive_entity_count() != kBystanders)) {
    std::fprintf(stderr, "FAIL: immediate destroy visited %llu nodes\n",
                 static_cast<unsigned long long>(visits));
    return 273;
  }
  return 0;
}

/// The names of `parent`'s children, in the order the World lists them.
std::string child_names(engine::runtime::World &world,
                        engine::runtime::Entity parent) {
  std::string names;
  world.for_each_child(parent, [&](engine::runtime::Entity child) noexcept {
    engine::runtime::NameComponent name{};
    if (world.get_name_component(child, &name)) {
      names += name.name;
    }
  });
  return names;
}

/// A parent's children keep one order: ascending entity index, the scene
/// file's order. Deleting an unrelated entity used to reshuffle them, since
/// the child links were rebuilt from the transform array's storage order,
/// which swap-and-pop removal rearranges; a save and reload then put them
/// back, so the editor and the player saw different orders.
int verify_sibling_order_is_stable() {
  using namespace engine::runtime;
  std::unique_ptr<World> world(new (std::nothrow) World());
  if (world == nullptr) {
    return 280;
  }
  auto named = [&world](const char *label, PersistentId parentId) noexcept {
    Transform transform{};
    transform.parentId = parentId;
    const Entity entity = world->create_scene_object(transform);
    NameComponent name{};
    std::snprintf(name.name, sizeof(name.name), "%s", label);
    return ((entity != kInvalidEntity) &&
            world->add_name_component(entity, name))
               ? entity
               : kInvalidEntity;
  };
  auto settle = [&world]() noexcept {
    world->begin_render_prep_phase();
    world->end_frame_phase();
  };
  const Entity unrelated = named("X", kInvalidPersistentId);
  const Entity late = named("D", kInvalidPersistentId);
  const Entity parent = named("P", kInvalidPersistentId);
  if ((unrelated == kInvalidEntity) || (late == kInvalidEntity) ||
      (parent == kInvalidEntity)) {
    return 281;
  }
  const PersistentId parentId = world->persistent_id(parent);
  if ((named("A", parentId) == kInvalidEntity) ||
      (named("B", parentId) == kInvalidEntity) ||
      (named("C", parentId) == kInvalidEntity)) {
    return 282;
  }
  settle();
  if (child_names(*world, parent) != "ABC") {
    return 283;
  }

  if (!world->destroy_entity(unrelated)) {
    return 284;
  }
  settle();
  if (child_names(*world, parent) != "ABC") {
    std::fprintf(stderr, "FAIL: deleting an unrelated entity left %s\n",
                 child_names(*world, parent).c_str());
    return 285;
  }

  // An older entity attached later takes its index's place, the same
  // before and after the next pass rebuilds the links.
  Transform lateTransform{};
  if (!world->get_transform(late, &lateTransform)) {
    return 286;
  }
  lateTransform.parentId = parentId;
  if (!world->add_transform(late, lateTransform) ||
      (child_names(*world, parent) != "DABC")) {
    return 287;
  }
  settle();
  if (child_names(*world, parent) != "DABC") {
    return 288;
  }

  // A save and a load keep the order.
  static char document[65536] = {};
  std::size_t size = 0U;
  std::unique_ptr<World> reloaded(new (std::nothrow) World());
  if ((reloaded == nullptr) ||
      !save_scene(*world, document, sizeof(document), &size) ||
      !load_scene(*reloaded, document, size)) {
    return 289;
  }
  const Entity reloadedParent = reloaded->find_entity_by_name("P");
  reloaded->begin_render_prep_phase();
  reloaded->end_frame_phase();
  if (child_names(*reloaded, reloadedParent) != "DABC") {
    std::fprintf(stderr, "FAIL: a reload listed %s\n",
                 child_names(*reloaded, reloadedParent).c_str());
    return 290;
  }
  return 0;
}

int main() {
  int result = verify_raw_and_scene_object_creation();
  if (result != 0) {
    return result;
  }

  result = verify_parent_trs_propagation_exact();
  if (result != 0) {
    return result;
  }

  result = verify_persistent_id_index();
  if (result != 0) {
    return result;
  }

  result = verify_begin_play_pending_count();
  if (result != 0) {
    return result;
  }

  result = verify_destroy_removes_script_component();
  if (result != 0) {
    return result;
  }

  result = verify_identity_paths_refuse_overflow();
  if (result != 0) {
    return result;
  }

  result = verify_hierarchical_transform_propagation();
  if (result != 0) {
    return result;
  }

  result = verify_persistent_index_tombstones();
  if (result != 0) {
    return result;
  }

  result = verify_persistent_index_rebuild_drops_dying_entity();
  if (result != 0) {
    return result;
  }

  result = verify_subtree_operations_cost_the_subtree();
  if (result != 0) {
    return result;
  }

  result = verify_hull_slot_exhaustion_collides_as_box();
  if (result != 0) {
    return result;
  }

  result = verify_transform_cycles_are_rejected();
  if (result != 0) {
    return result;
  }

  result = verify_physics_follows_transform_hierarchy();
  if (result != 0) {
    return result;
  }

  result = verify_cascade_destroy_subtree();
  if (result != 0) {
    return result;
  }

  result = verify_physics_ingress_validation();
  if (result != 0) {
    return result;
  }

  result = verify_transform_rotation_ingress();
  if (result != 0) {
    return result;
  }

  result = verify_physics_ingress_clamps();
  if (result != 0) {
    return result;
  }

  result = verify_reset_world_phase_independent();
  if (result != 0) {
    return result;
  }

  result = verify_for_each_alive_visits_all_while_destroying();
  if (result != 0) {
    return result;
  }

  result = verify_sibling_order_is_stable();
  if (result != 0) {
    return result;
  }

  return verify_variadic_for_each();
}
