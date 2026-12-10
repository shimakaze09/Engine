// World access for scripting's bindings: entity identity, lookup and
// iteration, component reads and writes, and entity lifecycle. The runtime
// fills the table; every operation that names an entity takes the full
// handle (index plus generation), so the World's own liveness check
// refuses a recycled handle instead of the bridge re-resolving the index
// to whichever entity holds it now.

#pragma once

#include "engine/core/reflect.h"
#include "engine/scripting/services/service_types.h"

namespace engine::scripting {

/// Entity capacity of the bound World; the runtime asserts it matches.
constexpr std::size_t kMaxWorldEntities = ENGINE_MAX_ENTITIES;

/// Visitor for the entity iteration operations.
using EntityVisitFn = void (*)(core::Entity entity, void *context) noexcept;

/// Visitor over entities that carry a ScriptComponent, in ascending entity
/// index: the one order every script hook dispatches in.
using ScriptedEntityVisitFn = void (*)(core::Entity entity,
                                       const math::ScriptComponent &script,
                                       void *context) noexcept;

/// World operations the runtime provides to scripting. Every pointer is
/// null until the runtime binds the table; callers test the ones they use.
struct WorldServices {
  // World identity and lookup. A handle is live only while its generation
  // matches; content_epoch advances whenever the World's whole contents
  // are replaced, so retained handles from an earlier scene are refused.
  bool (*is_input_phase)(runtime::World *world) noexcept = nullptr;
  bool (*is_alive)(runtime::World *world,
                   core::Entity entity) noexcept = nullptr;
  std::uint32_t (*content_epoch)(runtime::World *world) noexcept = nullptr;
  std::size_t (*alive_entity_count)(runtime::World *world) noexcept = nullptr;
  core::Entity (*find_entity_by_name)(runtime::World *world,
                                      const char *name) noexcept = nullptr;
  core::Entity (*find_entity_by_persistent_id)(
      runtime::World *world, core::PersistentId persistentId) noexcept =
      nullptr;
  core::PersistentId (*persistent_id)(runtime::World *world,
                                      core::Entity entity) noexcept = nullptr;

  /// Creates a scene object, at `transform` when one is given.
  core::Entity (*create_scene_object_op)(
      runtime::World *world,
      const runtime::Transform *transform) noexcept = nullptr;

  /// Clones every persistent component of `source` onto a fresh scene
  /// object, renaming the copy. Transactional: any component copy failure
  /// destroys the partial clone and returns kInvalidEntity.
  core::Entity (*clone_entity_op)(runtime::World *world,
                                  core::Entity source) noexcept = nullptr;

  // Iteration, in the World's own order.
  void (*for_each_alive)(runtime::World *world, EntityVisitFn visit,
                         void *context) noexcept = nullptr;
  void (*for_each_child)(runtime::World *world, core::Entity parent,
                         EntityVisitFn visit, void *context) noexcept = nullptr;
  void (*for_each_subtree_member)(runtime::World *world, core::Entity root,
                                  EntityVisitFn visit,
                                  void *context) noexcept = nullptr;
  void (*for_each_needs_begin_play)(runtime::World *world, EntityVisitFn visit,
                                    void *context) noexcept = nullptr;
  void (*for_each_pending_destroy)(runtime::World *world, EntityVisitFn visit,
                                   void *context) noexcept = nullptr;
  void (*for_each_scripted_entity)(runtime::World *world,
                                   ScriptedEntityVisitFn visit,
                                   void *context) noexcept = nullptr;
  bool (*has_begun_play)(runtime::World *world,
                         core::Entity entity) noexcept = nullptr;
  void (*mark_begin_play_done)(runtime::World *world,
                               core::Entity entity) noexcept = nullptr;

  // Component reads.
  bool (*get_transform_op)(runtime::World *world, core::Entity entity,
                           runtime::Transform *outTransform) noexcept = nullptr;
  bool (*get_rigid_body_op)(runtime::World *world, core::Entity entity,
                            runtime::RigidBody *outRigidBody) noexcept =
      nullptr;
  bool (*get_mesh_component_op)(
      runtime::World *world, core::Entity entity,
      runtime::MeshComponent *outComponent) noexcept = nullptr;
  bool (*get_name_component_op)(
      runtime::World *world, core::Entity entity,
      runtime::NameComponent *outComponent) noexcept = nullptr;
  bool (*get_collider_op)(runtime::World *world, core::Entity entity,
                          runtime::Collider *outCollider) noexcept = nullptr;
  bool (*get_light_component_op)(
      runtime::World *world, core::Entity entity,
      runtime::LightComponent *outComponent) noexcept = nullptr;
  bool (*has_light_component)(runtime::World *world,
                              core::Entity entity) noexcept = nullptr;
  bool (*get_point_light_component_op)(
      runtime::World *world, core::Entity entity,
      runtime::PointLightComponent *outComponent) noexcept = nullptr;
  bool (*get_spot_light_component_op)(
      runtime::World *world, core::Entity entity,
      runtime::SpotLightComponent *outComponent) noexcept = nullptr;
  bool (*get_script_component_op)(
      runtime::World *world, core::Entity entity,
      runtime::ScriptComponent *outComponent) noexcept = nullptr;
  bool (*get_spring_arm_op)(runtime::World *world, core::Entity entity,
                            math::SpringArmComponent *outComponent) noexcept =
      nullptr;
  bool (*get_camera_component_op)(
      runtime::World *world, core::Entity entity,
      math::CameraComponent *outComponent) noexcept = nullptr;
  bool (*get_tag_set_component_op)(
      runtime::World *world, core::Entity entity,
      math::TagSetComponent *outComponent) noexcept = nullptr;

  /// The entity's behaviour list, or null when it has none or the handle
  /// is stale; valid until the World is next mutated.
  const math::ScriptComponent *(*find_script_component_op)(
      runtime::World *world, core::Entity entity) noexcept = nullptr;

  /// The entity's script property overrides, or null when it has none or
  /// the handle is stale; valid until the World is next mutated.
  const math::ScriptPropertiesComponent *(*find_script_properties_op)(
      runtime::World *world, core::Entity entity) noexcept = nullptr;
  bool (*get_character_controller_op)(
      runtime::World *world, core::Entity entity,
      math::CharacterControllerComponent *outComponent) noexcept = nullptr;

  /// World::find_entities_by_tag: up to `capacity` entities carrying `tag`
  /// in ascending entity index; returns how many carry it.
  std::size_t (*find_entities_by_tag)(runtime::World *world, const char *tag,
                                      core::Entity *out,
                                      std::size_t capacity) noexcept = nullptr;

  /// True when the entity's collider carries a resident convex hull.
  bool (*has_convex_hull_payload)(runtime::World *world,
                                  core::Entity entity) noexcept = nullptr;

  // World mutation operations (also called from the deferred queue).
  bool (*destroy_entity_op)(runtime::World *world,
                            core::Entity entity) noexcept = nullptr;
  bool (*add_transform_op)(runtime::World *world, core::Entity entity,
                           const runtime::Transform &transform) noexcept =
      nullptr;
  bool (*add_rigid_body_op)(runtime::World *world, core::Entity entity,
                            const runtime::RigidBody &rigidBody) noexcept =
      nullptr;
  bool (*add_collider_op)(runtime::World *world, core::Entity entity,
                          const runtime::Collider &collider) noexcept = nullptr;
  bool (*add_mesh_component_op)(
      runtime::World *world, core::Entity entity,
      const runtime::MeshComponent &component) noexcept = nullptr;
  bool (*add_name_component_op)(
      runtime::World *world, core::Entity entity,
      const runtime::NameComponent &component) noexcept = nullptr;
  bool (*add_light_component_op)(
      runtime::World *world, core::Entity entity,
      const runtime::LightComponent &component) noexcept = nullptr;
  bool (*remove_light_component_op)(runtime::World *world,
                                    core::Entity entity) noexcept = nullptr;
  bool (*add_point_light_component_op)(
      runtime::World *world, core::Entity entity,
      const runtime::PointLightComponent &component) noexcept = nullptr;
  bool (*remove_point_light_component_op)(
      runtime::World *world, core::Entity entity) noexcept = nullptr;
  bool (*add_spot_light_component_op)(
      runtime::World *world, core::Entity entity,
      const runtime::SpotLightComponent &component) noexcept = nullptr;
  bool (*remove_spot_light_component_op)(
      runtime::World *world, core::Entity entity) noexcept = nullptr;
  bool (*add_script_component_op)(
      runtime::World *world, core::Entity entity,
      const runtime::ScriptComponent &component) noexcept = nullptr;
  bool (*remove_script_component_op)(runtime::World *world,
                                     core::Entity entity) noexcept = nullptr;
  bool (*add_spring_arm_op)(
      runtime::World *world, core::Entity entity,
      const math::SpringArmComponent &component) noexcept = nullptr;
  bool (*add_camera_component_op)(
      runtime::World *world, core::Entity entity,
      const math::CameraComponent &component) noexcept = nullptr;
  bool (*remove_camera_component_op)(runtime::World *world,
                                     core::Entity entity) noexcept = nullptr;
  bool (*add_tag_set_component_op)(
      runtime::World *world, core::Entity entity,
      const math::TagSetComponent &component) noexcept = nullptr;
  bool (*remove_tag_set_component_op)(runtime::World *world,
                                      core::Entity entity) noexcept = nullptr;
  bool (*add_character_controller_op)(
      runtime::World *world, core::Entity entity,
      const math::CharacterControllerComponent &component) noexcept = nullptr;
  bool (*remove_character_controller_op)(
      runtime::World *world, core::Entity entity) noexcept = nullptr;
  // Component views: every persistent component type, generically. Types
  // are numbered 0..component_type_count() in the scene file's row order.
  std::size_t (*component_type_count)() noexcept = nullptr;
  /// Type `index`'s scene key (the name scripts use, as a scene file does)
  /// and its reflected descriptor, null for a type reflection does not
  /// describe; false past the end.
  bool (*component_type_at)(std::size_t index, const char **sceneKey,
                            const core::TypeDescriptor **descriptor) noexcept =
      nullptr;
  /// Copies the entity's component of type `index` into `out`, which holds
  /// `capacity` bytes, at least the descriptor's size; false when it has
  /// none. Reads the World, not writes still queued.
  bool (*read_component)(runtime::World *world, core::Entity entity,
                         std::size_t index, void *out,
                         std::size_t capacity) noexcept = nullptr;
};

} // namespace engine::scripting
