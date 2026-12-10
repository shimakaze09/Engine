// Owns deferred world-mutation queueing for the scripting module.

#include "deferred_mutations.h"

#include "engine/core/logging.h"
#include "engine/scripting/deferred_mutations.h"
#include "engine/scripting/services/physics_services.h"
#include "engine/scripting/services/world_services.h"
#include "runtime_binding.h"

#include <cstddef>
#include <cstdint>
#include <cstdio>
#include <cstring>
#include <mutex>

namespace engine::scripting {
namespace {

/// Enumerates deferred mutation type values used by the engine.
enum class DeferredMutationType : std::uint8_t {
  DestroyEntity,
  SetTransform,
  AddRigidBody,
  AddCollider,
  AddMeshComponent,
  AddNameComponent,
  AddLightComponent,
  RemoveLightComponent,
  AddScriptComponent,
  RemoveScriptComponent,
  AddPointLightComponent,
  RemovePointLightComponent,
  AddSpotLightComponent,
  RemoveSpotLightComponent,
  AddSpringArm,
  AddCameraComponent,
  RemoveCameraComponent,
  AddTagSetComponent,
  RemoveTagSetComponent,
  AddCharacterController,
  RemoveCharacterController,
};

struct DeferredMutation final {
  DeferredMutationType type = DeferredMutationType::DestroyEntity;
  runtime::Entity entity{};
  runtime::Transform transform{};
  runtime::RigidBody rigidBody{};
  runtime::Collider collider{};
  runtime::MeshComponent meshComponent{};
  runtime::NameComponent nameComponent{};
  runtime::LightComponent lightComponent{};
  // The one script add_script_component sets; a whole behaviour list would
  // grow every queued record by a kilobyte.
  char scriptPath[math::ScriptBehaviour::kMaxPathLength + 1U] = {};
  runtime::PointLightComponent pointLightComponent{};
  runtime::SpotLightComponent spotLightComponent{};
  math::SpringArmComponent springArm{};
  math::CameraComponent cameraComponent{};
  math::TagSetComponent tagSetComponent{};
  math::CharacterControllerComponent characterController{};
  // A script transform write is a teleport: the moved body wakes, so a
  // sleeper taken somewhere new never hangs there asleep.
  bool wakeBody = false;
  // World content epoch at queue time. A scene replacement assigns a fresh
  // World over the live one and restarts entity generations, so the new
  // scene's entity at the same index carries the same {index, generation}
  // and is_alive alone cannot tell it from the queued target; the epoch
  // is the identity that changes.
  std::uint32_t contentEpoch = 0U;
};

constexpr std::size_t kMaxDeferredMutations = 2048U;
DeferredMutation g_deferredMutations[kMaxDeferredMutations]{};
std::size_t g_deferredMutationCount = 0U;
std::mutex g_deferredMutationMutex{};

/// Content epoch of the bound World, or 0 when no World is bound.
std::uint32_t bound_world_content_epoch() noexcept {
  const ScriptingRuntimeBinding &binding = runtime_binding();
  return runtime_bound() ? binding.worldServices->content_epoch(binding.world) : 0U;
}

/// Queues one deferred mutation for the next safe flush point, stamped
/// with the bound World's current content epoch. The queue state is
/// mutex-guarded; flush releases the lock around each apply so on_end_play
/// callbacks queueing further mutations cannot deadlock.
bool queue_deferred_mutation(const DeferredMutation &mutation) noexcept {
  const std::uint32_t contentEpoch = bound_world_content_epoch();
  std::lock_guard<std::mutex> lock(g_deferredMutationMutex);
  if (g_deferredMutationCount >= kMaxDeferredMutations) {
    core::log_message(core::LogLevel::Error, "scripting",
                      "deferred mutation queue overflow");
    return false;
  }

  g_deferredMutations[g_deferredMutationCount] = mutation;
  g_deferredMutations[g_deferredMutationCount].contentEpoch = contentEpoch;
  ++g_deferredMutationCount;
  return true;
}

/// Returns whether a deferred mutation still targets the same live entity.
bool is_deferred_entity_current(runtime::World *world,
                                runtime::Entity entity) noexcept {
  return (world != nullptr) && runtime_bound() &&
         runtime_binding().worldServices->is_alive(world, entity);
}

/// Pending-read outcome: nothing queued, a queued snapshot, or a queued
/// removal/destruction that invalidates the component.
enum class PendingRead : std::uint8_t { None, Value, Removed };

/// Finds the newest queued mutation affecting entity's component of the
/// given snapshot type; a queued destroy (or matching remove) wins over
/// older snapshots so setters cannot resurrect the component.
/// Entries queued against an earlier content epoch belong to a replaced
/// scene and are invisible here, exactly as the flush will drop them.
PendingRead find_pending_snapshot(runtime::Entity entity,
                                  DeferredMutationType snapshotType,
                                  DeferredMutationType removeType,
                                  bool hasRemoveType,
                                  DeferredMutation *out) noexcept {
  const std::uint32_t liveEpoch = bound_world_content_epoch();
  std::lock_guard<std::mutex> lock(g_deferredMutationMutex);
  for (std::size_t i = g_deferredMutationCount; i > 0U; --i) {
    const DeferredMutation &mutation = g_deferredMutations[i - 1U];
    if (!(mutation.entity == entity) || (mutation.contentEpoch != liveEpoch)) {
      continue;
    }
    if ((mutation.type == DeferredMutationType::DestroyEntity) ||
        (hasRemoveType && (mutation.type == removeType))) {
      return PendingRead::Removed;
    }
    if (mutation.type == snapshotType) {
      *out = mutation;
      return PendingRead::Value;
    }
  }
  return PendingRead::None;
}

} // namespace

/// Reads the entity's transform through any pending queued write.
bool latest_transform(runtime::Entity entity,
                      runtime::Transform *outTransform) noexcept {
  const ScriptingRuntimeBinding &binding = runtime_binding();
  if (!runtime_bound() || (outTransform == nullptr)) {
    return false;
  }
  DeferredMutation pending{};
  switch (find_pending_snapshot(entity, DeferredMutationType::SetTransform,
                                DeferredMutationType::SetTransform, false,
                                &pending)) {
  case PendingRead::Value:
    *outTransform = pending.transform;
    return true;
  case PendingRead::Removed:
    return false;
  case PendingRead::None:
    break;
  }
  return binding.worldServices->get_transform_op(binding.world, entity, outTransform);
}

/// Reads the entity's rigid body through any pending queued write.
bool latest_rigid_body(runtime::Entity entity,
                       runtime::RigidBody *outRigidBody) noexcept {
  const ScriptingRuntimeBinding &binding = runtime_binding();
  if (!runtime_bound() || (outRigidBody == nullptr)) {
    return false;
  }
  DeferredMutation pending{};
  switch (find_pending_snapshot(entity, DeferredMutationType::AddRigidBody,
                                DeferredMutationType::AddRigidBody, false,
                                &pending)) {
  case PendingRead::Value:
    *outRigidBody = pending.rigidBody;
    return true;
  case PendingRead::Removed:
    return false;
  case PendingRead::None:
    break;
  }
  return binding.worldServices->get_rigid_body_op(binding.world, entity, outRigidBody);
}

/// Reads the entity's collider through any pending queued write.
bool latest_collider(runtime::Entity entity,
                     runtime::Collider *outCollider) noexcept {
  const ScriptingRuntimeBinding &binding = runtime_binding();
  if (!runtime_bound() || (outCollider == nullptr)) {
    return false;
  }
  DeferredMutation pending{};
  switch (find_pending_snapshot(entity, DeferredMutationType::AddCollider,
                                DeferredMutationType::AddCollider, false,
                                &pending)) {
  case PendingRead::Value:
    *outCollider = pending.collider;
    return true;
  case PendingRead::Removed:
    return false;
  case PendingRead::None:
    break;
  }
  return binding.worldServices->get_collider_op(binding.world, entity, outCollider);
}

/// Reads the entity's mesh component through any pending queued write.
bool latest_mesh_component(runtime::Entity entity,
                           runtime::MeshComponent *outComponent) noexcept {
  const ScriptingRuntimeBinding &binding = runtime_binding();
  if (!runtime_bound() || (outComponent == nullptr)) {
    return false;
  }
  DeferredMutation pending{};
  switch (find_pending_snapshot(entity,
                                DeferredMutationType::AddMeshComponent,
                                DeferredMutationType::AddMeshComponent, false,
                                &pending)) {
  case PendingRead::Value:
    *outComponent = pending.meshComponent;
    return true;
  case PendingRead::Removed:
    return false;
  case PendingRead::None:
    break;
  }
  return binding.worldServices->get_mesh_component_op(binding.world, entity, outComponent);
}

bool latest_name_component(runtime::Entity entity,
                           runtime::NameComponent *outComponent) noexcept {
  const ScriptingRuntimeBinding &binding = runtime_binding();
  if (!runtime_bound() || (outComponent == nullptr)) {
    return false;
  }
  DeferredMutation pending{};
  switch (find_pending_snapshot(entity,
                                DeferredMutationType::AddNameComponent,
                                DeferredMutationType::AddNameComponent, false,
                                &pending)) {
  case PendingRead::Value:
    *outComponent = pending.nameComponent;
    return true;
  case PendingRead::Removed:
    return false;
  case PendingRead::None:
    break;
  }
  return binding.worldServices->get_name_component_op(binding.world, entity,
                                                 outComponent);
}

/// Reads the entity's light component through any pending queued write;
/// a queued removal reports the component as absent.
bool latest_light_component(runtime::Entity entity,
                            runtime::LightComponent *outComponent) noexcept {
  const ScriptingRuntimeBinding &binding = runtime_binding();
  if (!runtime_bound() || (outComponent == nullptr)) {
    return false;
  }
  DeferredMutation pending{};
  switch (find_pending_snapshot(entity,
                                DeferredMutationType::AddLightComponent,
                                DeferredMutationType::RemoveLightComponent,
                                true, &pending)) {
  case PendingRead::Value:
    *outComponent = pending.lightComponent;
    return true;
  case PendingRead::Removed:
    return false;
  case PendingRead::None:
    break;
  }
  return binding.worldServices->get_light_component_op(binding.world, entity, outComponent);
}

bool latest_point_light_component(
    runtime::Entity entity,
    runtime::PointLightComponent *outComponent) noexcept {
  const ScriptingRuntimeBinding &binding = runtime_binding();
  if (!runtime_bound() || (outComponent == nullptr)) {
    return false;
  }
  DeferredMutation pending{};
  switch (find_pending_snapshot(entity,
                                DeferredMutationType::AddPointLightComponent,
                                DeferredMutationType::RemovePointLightComponent,
                                true, &pending)) {
  case PendingRead::Value:
    *outComponent = pending.pointLightComponent;
    return true;
  case PendingRead::Removed:
    return false;
  case PendingRead::None:
    break;
  }
  return binding.worldServices->get_point_light_component_op(binding.world, entity, outComponent);
}

bool latest_spot_light_component(
    runtime::Entity entity,
    runtime::SpotLightComponent *outComponent) noexcept {
  const ScriptingRuntimeBinding &binding = runtime_binding();
  if (!runtime_bound() || (outComponent == nullptr)) {
    return false;
  }
  DeferredMutation pending{};
  switch (find_pending_snapshot(entity,
                                DeferredMutationType::AddSpotLightComponent,
                                DeferredMutationType::RemoveSpotLightComponent,
                                true, &pending)) {
  case PendingRead::Value:
    *outComponent = pending.spotLightComponent;
    return true;
  case PendingRead::Removed:
    return false;
  case PendingRead::None:
    break;
  }
  return binding.worldServices->get_spot_light_component_op(binding.world, entity, outComponent);
}

bool latest_spring_arm(runtime::Entity entity,
                       math::SpringArmComponent *outComponent) noexcept {
  const ScriptingRuntimeBinding &binding = runtime_binding();
  if (!runtime_bound() || (outComponent == nullptr)) {
    return false;
  }
  DeferredMutation pending{};
  switch (find_pending_snapshot(entity, DeferredMutationType::AddSpringArm,
                                DeferredMutationType::AddSpringArm, false,
                                &pending)) {
  case PendingRead::Value:
    *outComponent = pending.springArm;
    return true;
  case PendingRead::Removed:
    return false;
  case PendingRead::None:
    break;
  }
  return binding.worldServices->get_spring_arm_op(binding.world, entity,
                                             outComponent);
}

bool latest_camera_component(runtime::Entity entity,
                             math::CameraComponent *outComponent) noexcept {
  const ScriptingRuntimeBinding &binding = runtime_binding();
  if (!runtime_bound() || (outComponent == nullptr)) {
    return false;
  }
  DeferredMutation pending{};
  switch (find_pending_snapshot(entity,
                                DeferredMutationType::AddCameraComponent,
                                DeferredMutationType::RemoveCameraComponent,
                                true, &pending)) {
  case PendingRead::Value:
    *outComponent = pending.cameraComponent;
    return true;
  case PendingRead::Removed:
    return false;
  case PendingRead::None:
    break;
  }
  return binding.worldServices->get_camera_component_op(binding.world, entity,
                                                   outComponent);
}

bool latest_tag_set_component(runtime::Entity entity,
                              math::TagSetComponent *outComponent) noexcept {
  const ScriptingRuntimeBinding &binding = runtime_binding();
  if (!runtime_bound() || (outComponent == nullptr)) {
    return false;
  }
  DeferredMutation pending{};
  switch (find_pending_snapshot(
      entity, DeferredMutationType::AddTagSetComponent,
      DeferredMutationType::RemoveTagSetComponent, true, &pending)) {
  case PendingRead::Value:
    *outComponent = pending.tagSetComponent;
    return true;
  case PendingRead::Removed:
    return false;
  case PendingRead::None:
    break;
  }
  return binding.worldServices->get_tag_set_component_op(binding.world, entity,
                                                    outComponent);
}

bool latest_character_controller(
    runtime::Entity entity,
    math::CharacterControllerComponent *outComponent) noexcept {
  const ScriptingRuntimeBinding &binding = runtime_binding();
  if (!runtime_bound() || (outComponent == nullptr)) {
    return false;
  }
  DeferredMutation pending{};
  switch (find_pending_snapshot(
      entity, DeferredMutationType::AddCharacterController,
      DeferredMutationType::RemoveCharacterController, true, &pending)) {
  case PendingRead::Value:
    *outComponent = pending.characterController;
    return true;
  case PendingRead::Removed:
    return false;
  case PendingRead::None:
    break;
  }
  return binding.worldServices->get_character_controller_op(binding.world, entity,
                                                       outComponent);
}

namespace {

/// Holders currently queuing every mutation (hold_world_mutations).
int g_mutationHolds = 0;
/// Nested on_end_play dispatches running (enter_end_play_dispatch).
int g_endPlayDispatchDepth = 0;
/// Runs before each destroy the queue applies (set_entity_destroy_hook).
EntityDestroyHook g_destroyHook = nullptr;

/// Fires the destroy hook, when one is installed, for `entity`.
void before_destroy(runtime::World *world, runtime::Entity entity) noexcept {
  if (g_destroyHook != nullptr) {
    g_destroyHook(world, entity);
  }
}

} // namespace

void set_entity_destroy_hook(EntityDestroyHook hook) noexcept {
  g_destroyHook = hook;
}

void hold_world_mutations() noexcept { ++g_mutationHolds; }

void release_world_mutations() noexcept {
  if (g_mutationHolds > 0) {
    --g_mutationHolds;
  }
}

void enter_end_play_dispatch() noexcept { ++g_endPlayDispatchDepth; }

void leave_end_play_dispatch() noexcept {
  if (g_endPlayDispatchDepth > 0) {
    --g_endPlayDispatchDepth;
  }
}

bool in_end_play_dispatch() noexcept { return g_endPlayDispatchDepth > 0; }

bool can_create_entities_now() noexcept {
  const ScriptingRuntimeBinding &binding = runtime_binding();
  return runtime_bound() && !in_end_play_dispatch() &&
         binding.worldServices->is_input_phase(binding.world);
}

bool can_apply_mutations_now() noexcept {
  return can_create_entities_now() && (g_mutationHolds == 0);
}

std::size_t deferred_mutation_count() noexcept {
  std::lock_guard<std::mutex> lock(g_deferredMutationMutex);
  return g_deferredMutationCount;
}

void truncate_deferred_mutations(std::size_t count) noexcept {
  std::lock_guard<std::mutex> lock(g_deferredMutationMutex);
  if (count < g_deferredMutationCount) {
    g_deferredMutationCount = count;
  }
}

/// Applies or queues entity destruction based on the current World phase.
/// Immediate destroys fire on_end_play for the subtree first.
bool apply_or_queue_destroy_entity(runtime::Entity entity) noexcept {
  const ScriptingRuntimeBinding &binding = runtime_binding();
  if ((binding.world == nullptr) || (binding.services == nullptr)) {
    return false;
  }

  if (can_apply_mutations_now()) {
    before_destroy(binding.world, entity);
    return binding.worldServices->destroy_entity_op(binding.world, entity);
  }

  DeferredMutation mutation{};
  mutation.type = DeferredMutationType::DestroyEntity;
  mutation.entity = entity;
  return queue_deferred_mutation(mutation);
}

/// Applies or queues a transform update based on the current World phase.
namespace {

// Wakes the entity's own rigid body, when it has one, after a teleport.
void wake_moved_body(const ScriptingRuntimeBinding &binding,
                     runtime::Entity entity) noexcept {
  if (binding.physicsServices->wake_body != nullptr) {
    binding.physicsServices->wake_body(binding.world, entity);
  }
}

} // namespace

/// Applies or queues a transform update based on the current World phase.
bool apply_or_queue_transform(runtime::Entity entity,
                              const runtime::Transform &transform,
                              bool wakeBody) noexcept {
  const ScriptingRuntimeBinding &binding = runtime_binding();
  if ((binding.world == nullptr) || (binding.services == nullptr)) {
    return false;
  }

  if (can_apply_mutations_now()) {
    if (!binding.worldServices->add_transform_op(binding.world, entity, transform)) {
      return false;
    }
    if (wakeBody) {
      wake_moved_body(binding, entity);
    }
    return true;
  }

  DeferredMutation mutation{};
  mutation.type = DeferredMutationType::SetTransform;
  mutation.entity = entity;
  mutation.transform = transform;
  mutation.wakeBody = wakeBody;
  return queue_deferred_mutation(mutation);
}

/// Applies or queues a rigid body update based on the current World phase.
bool apply_or_queue_rigid_body(runtime::Entity entity,
                               const runtime::RigidBody &rigidBody) noexcept {
  const ScriptingRuntimeBinding &binding = runtime_binding();
  if ((binding.world == nullptr) || (binding.services == nullptr)) {
    return false;
  }

  if (can_apply_mutations_now()) {
    return binding.worldServices->add_rigid_body_op(binding.world, entity,
                                               rigidBody);
  }

  DeferredMutation mutation{};
  mutation.type = DeferredMutationType::AddRigidBody;
  mutation.entity = entity;
  mutation.rigidBody = rigidBody;
  return queue_deferred_mutation(mutation);
}

/// Applies or queues a collider update based on the current World phase.
bool apply_or_queue_collider(runtime::Entity entity,
                             const runtime::Collider &collider) noexcept {
  const ScriptingRuntimeBinding &binding = runtime_binding();
  if ((binding.world == nullptr) || (binding.services == nullptr)) {
    return false;
  }

  if (can_apply_mutations_now()) {
    return binding.worldServices->add_collider_op(binding.world, entity,
                                             collider);
  }

  DeferredMutation mutation{};
  mutation.type = DeferredMutationType::AddCollider;
  mutation.entity = entity;
  mutation.collider = collider;
  return queue_deferred_mutation(mutation);
}

/// Applies or queues a mesh component update based on the current World phase.
bool apply_or_queue_mesh_component(
    runtime::Entity entity, const runtime::MeshComponent &component) noexcept {
  const ScriptingRuntimeBinding &binding = runtime_binding();
  if ((binding.world == nullptr) || (binding.services == nullptr)) {
    return false;
  }

  if (can_apply_mutations_now()) {
    return binding.worldServices->add_mesh_component_op(binding.world, entity,
                                                   component);
  }

  DeferredMutation mutation{};
  mutation.type = DeferredMutationType::AddMeshComponent;
  mutation.entity = entity;
  mutation.meshComponent = component;
  return queue_deferred_mutation(mutation);
}

/// Applies or queues a name component update based on the current World phase.
bool apply_or_queue_name_component(
    runtime::Entity entity, const runtime::NameComponent &component) noexcept {
  const ScriptingRuntimeBinding &binding = runtime_binding();
  if ((binding.world == nullptr) || (binding.services == nullptr)) {
    return false;
  }

  if (can_apply_mutations_now()) {
    return binding.worldServices->add_name_component_op(binding.world, entity,
                                                   component);
  }

  DeferredMutation mutation{};
  mutation.type = DeferredMutationType::AddNameComponent;
  mutation.entity = entity;
  mutation.nameComponent = component;
  return queue_deferred_mutation(mutation);
}

/// Applies or queues a light component update based on the current World phase.
bool apply_or_queue_light_component(
    runtime::Entity entity, const runtime::LightComponent &component) noexcept {
  const ScriptingRuntimeBinding &binding = runtime_binding();
  if ((binding.world == nullptr) || (binding.services == nullptr)) {
    return false;
  }

  if (can_apply_mutations_now()) {
    return binding.worldServices->add_light_component_op(binding.world, entity,
                                                    component);
  }

  DeferredMutation mutation{};
  mutation.type = DeferredMutationType::AddLightComponent;
  mutation.entity = entity;
  mutation.lightComponent = component;
  return queue_deferred_mutation(mutation);
}

/// Applies or queues light component removal based on the current World phase.
bool apply_or_queue_remove_light_component(runtime::Entity entity) noexcept {
  const ScriptingRuntimeBinding &binding = runtime_binding();
  if ((binding.world == nullptr) || (binding.services == nullptr)) {
    return false;
  }

  if (can_apply_mutations_now()) {
    return binding.worldServices->remove_light_component_op(binding.world,
                                                       entity);
  }

  DeferredMutation mutation{};
  mutation.type = DeferredMutationType::RemoveLightComponent;
  mutation.entity = entity;
  return queue_deferred_mutation(mutation);
}

namespace {

/// The behaviour list holding only `scriptPath`, enabled.
runtime::ScriptComponent single_script_component(
    const char *scriptPath) noexcept {
  runtime::ScriptComponent component{};
  std::snprintf(component.behaviours[0].scriptPath,
                sizeof(component.behaviours[0].scriptPath), "%s", scriptPath);
  return component;
}

} // namespace

/// Applies or queues a script component update based on the current World phase.
bool apply_or_queue_script_component(runtime::Entity entity,
                                     const char *scriptPath) noexcept {
  const ScriptingRuntimeBinding &binding = runtime_binding();
  if ((binding.world == nullptr) || (binding.services == nullptr) ||
      (scriptPath == nullptr) ||
      (std::strlen(scriptPath) > math::ScriptBehaviour::kMaxPathLength)) {
    return false;
  }

  if (can_apply_mutations_now()) {
    return binding.worldServices->add_script_component_op(
        binding.world, entity, single_script_component(scriptPath));
  }

  DeferredMutation mutation{};
  mutation.type = DeferredMutationType::AddScriptComponent;
  mutation.entity = entity;
  std::memcpy(mutation.scriptPath, scriptPath, std::strlen(scriptPath));
  return queue_deferred_mutation(mutation);
}

/// Applies or queues script component removal based on the current World phase.
bool apply_or_queue_remove_script_component(runtime::Entity entity) noexcept {
  const ScriptingRuntimeBinding &binding = runtime_binding();
  if ((binding.world == nullptr) || (binding.services == nullptr)) {
    return false;
  }

  if (can_apply_mutations_now()) {
    return binding.worldServices->remove_script_component_op(binding.world,
                                                        entity);
  }

  DeferredMutation mutation{};
  mutation.type = DeferredMutationType::RemoveScriptComponent;
  mutation.entity = entity;
  return queue_deferred_mutation(mutation);
}

/// Applies or queues a point light update based on the current World phase.
bool apply_or_queue_point_light_component(
    runtime::Entity entity,
    const runtime::PointLightComponent &component) noexcept {
  const ScriptingRuntimeBinding &binding = runtime_binding();
  if ((binding.world == nullptr) || (binding.services == nullptr)) {
    return false;
  }

  if (can_apply_mutations_now()) {
    return binding.worldServices->add_point_light_component_op(binding.world,
                                                          entity, component);
  }

  DeferredMutation mutation{};
  mutation.type = DeferredMutationType::AddPointLightComponent;
  mutation.entity = entity;
  mutation.pointLightComponent = component;
  return queue_deferred_mutation(mutation);
}

/// Applies or queues point light removal based on the current World phase.
bool apply_or_queue_remove_point_light_component(
    runtime::Entity entity) noexcept {
  const ScriptingRuntimeBinding &binding = runtime_binding();
  if ((binding.world == nullptr) || (binding.services == nullptr)) {
    return false;
  }

  if (can_apply_mutations_now()) {
    return binding.worldServices->remove_point_light_component_op(binding.world,
                                                             entity);
  }

  DeferredMutation mutation{};
  mutation.type = DeferredMutationType::RemovePointLightComponent;
  mutation.entity = entity;
  return queue_deferred_mutation(mutation);
}

/// Applies or queues a spot light update based on the current World phase.
bool apply_or_queue_spot_light_component(
    runtime::Entity entity,
    const runtime::SpotLightComponent &component) noexcept {
  const ScriptingRuntimeBinding &binding = runtime_binding();
  if ((binding.world == nullptr) || (binding.services == nullptr)) {
    return false;
  }

  if (can_apply_mutations_now()) {
    return binding.worldServices->add_spot_light_component_op(binding.world,
                                                         entity, component);
  }

  DeferredMutation mutation{};
  mutation.type = DeferredMutationType::AddSpotLightComponent;
  mutation.entity = entity;
  mutation.spotLightComponent = component;
  return queue_deferred_mutation(mutation);
}

/// Applies or queues spot light removal based on the current World phase.
bool apply_or_queue_remove_spot_light_component(
    runtime::Entity entity) noexcept {
  const ScriptingRuntimeBinding &binding = runtime_binding();
  if ((binding.world == nullptr) || (binding.services == nullptr)) {
    return false;
  }

  if (can_apply_mutations_now()) {
    return binding.worldServices->remove_spot_light_component_op(binding.world,
                                                            entity);
  }

  DeferredMutation mutation{};
  mutation.type = DeferredMutationType::RemoveSpotLightComponent;
  mutation.entity = entity;
  return queue_deferred_mutation(mutation);
}

bool apply_or_queue_spring_arm(runtime::Entity entity,
                               const math::SpringArmComponent &component) noexcept {
  const ScriptingRuntimeBinding &binding = runtime_binding();
  if (!runtime_bound()) {
    return false;
  }

  if (can_apply_mutations_now()) {
    return binding.worldServices->add_spring_arm_op(binding.world, entity,
                                               component);
  }

  DeferredMutation mutation{};
  mutation.type = DeferredMutationType::AddSpringArm;
  mutation.entity = entity;
  mutation.springArm = component;
  return queue_deferred_mutation(mutation);
}

bool apply_or_queue_camera_component(
    runtime::Entity entity, const math::CameraComponent &component) noexcept {
  const ScriptingRuntimeBinding &binding = runtime_binding();
  if (!runtime_bound()) {
    return false;
  }

  if (can_apply_mutations_now()) {
    return binding.worldServices->add_camera_component_op(binding.world, entity,
                                                     component);
  }

  DeferredMutation mutation{};
  mutation.type = DeferredMutationType::AddCameraComponent;
  mutation.entity = entity;
  mutation.cameraComponent = component;
  return queue_deferred_mutation(mutation);
}

bool apply_or_queue_tag_set_component(
    runtime::Entity entity, const math::TagSetComponent &component) noexcept {
  const ScriptingRuntimeBinding &binding = runtime_binding();
  if (!runtime_bound()) {
    return false;
  }

  if (can_apply_mutations_now()) {
    return binding.worldServices->add_tag_set_component_op(binding.world, entity,
                                                      component);
  }

  DeferredMutation mutation{};
  mutation.type = DeferredMutationType::AddTagSetComponent;
  mutation.entity = entity;
  mutation.tagSetComponent = component;
  return queue_deferred_mutation(mutation);
}

bool apply_or_queue_remove_tag_set_component(runtime::Entity entity) noexcept {
  const ScriptingRuntimeBinding &binding = runtime_binding();
  if (!runtime_bound()) {
    return false;
  }

  if (can_apply_mutations_now()) {
    return binding.worldServices->remove_tag_set_component_op(binding.world, entity);
  }

  DeferredMutation mutation{};
  mutation.type = DeferredMutationType::RemoveTagSetComponent;
  mutation.entity = entity;
  return queue_deferred_mutation(mutation);
}

bool apply_or_queue_character_controller(
    runtime::Entity entity,
    const math::CharacterControllerComponent &component) noexcept {
  const ScriptingRuntimeBinding &binding = runtime_binding();
  if (!runtime_bound()) {
    return false;
  }

  if (can_apply_mutations_now()) {
    return binding.worldServices->add_character_controller_op(binding.world, entity,
                                                         component);
  }

  DeferredMutation mutation{};
  mutation.type = DeferredMutationType::AddCharacterController;
  mutation.entity = entity;
  mutation.characterController = component;
  return queue_deferred_mutation(mutation);
}

bool apply_or_queue_remove_character_controller(
    runtime::Entity entity) noexcept {
  const ScriptingRuntimeBinding &binding = runtime_binding();
  if (!runtime_bound()) {
    return false;
  }

  if (can_apply_mutations_now()) {
    return binding.worldServices->remove_character_controller_op(binding.world,
                                                            entity);
  }

  DeferredMutation mutation{};
  mutation.type = DeferredMutationType::RemoveCharacterController;
  mutation.entity = entity;
  return queue_deferred_mutation(mutation);
}

bool apply_or_queue_remove_camera_component(runtime::Entity entity) noexcept {
  const ScriptingRuntimeBinding &binding = runtime_binding();
  if (!runtime_bound()) {
    return false;
  }

  if (can_apply_mutations_now()) {
    return binding.worldServices->remove_camera_component_op(binding.world, entity);
  }

  DeferredMutation mutation{};
  mutation.type = DeferredMutationType::RemoveCameraComponent;
  mutation.entity = entity;
  return queue_deferred_mutation(mutation);
}

/// Flushes queued mutations against a snapshot of the current count:
/// applying a destroy runs on_end_play, which may queue new mutations —
/// those append past the snapshot and survive into the next flush. Each
/// mutation is copied out under the queue lock and applied unlocked so
/// re-entrant queueing cannot deadlock. Apply failures, mutations dropped
/// because their target entity died, and mutations queued before a scene
/// replacement (whose target index may now belong to an unrelated entity
/// of the new scene) are counted and reported in one summary log instead
/// of being silently discarded.
void flush_deferred_mutations() noexcept {
  static_cast<void>(flush_deferred_mutations_prefix(kMaxDeferredMutations));
}

std::size_t flush_deferred_mutations_prefix(std::size_t limit) noexcept {
  const ScriptingRuntimeBinding &binding = runtime_binding();
  if ((binding.world == nullptr) || (binding.services == nullptr) ||
      !can_apply_mutations_now()) {
    return 0U;
  }

  std::size_t count = 0U;
  {
    std::lock_guard<std::mutex> lock(g_deferredMutationMutex);
    count = (limit < g_deferredMutationCount) ? limit : g_deferredMutationCount;
  }
  if (count == 0U) {
    return 0U;
  }

  const std::uint32_t liveEpoch = binding.worldServices->content_epoch(binding.world);
  std::size_t failedApplies = 0U;
  std::size_t deadTargets = 0U;
  std::size_t staleEpochTargets = 0U;
  const auto note = [&failedApplies](bool applied) noexcept {
    if (!applied) {
      ++failedApplies;
    }
  };

  for (std::size_t i = 0U; i < count; ++i) {
    DeferredMutation mutation{};
    {
      std::lock_guard<std::mutex> lock(g_deferredMutationMutex);
      mutation = g_deferredMutations[i];
    }
    if (mutation.contentEpoch != liveEpoch) {
      ++staleEpochTargets;
      continue;
    }
    if (!is_deferred_entity_current(binding.world, mutation.entity)) {
      ++deadTargets;
      continue;
    }
    switch (mutation.type) {
    case DeferredMutationType::DestroyEntity:
      before_destroy(binding.world, mutation.entity);
      note(binding.worldServices->destroy_entity_op(binding.world,
                                               mutation.entity));
      break;
    case DeferredMutationType::SetTransform: {
      const bool transformUpdated = binding.worldServices->add_transform_op(
          binding.world, mutation.entity, mutation.transform);
      note(transformUpdated);
      if (transformUpdated && mutation.wakeBody) {
        wake_moved_body(binding, mutation.entity);
      }
      break;
    }
    case DeferredMutationType::AddRigidBody:
      note(binding.worldServices->add_rigid_body_op(binding.world, mutation.entity,
                                               mutation.rigidBody));
      break;
    case DeferredMutationType::AddCollider:
      note(binding.worldServices->add_collider_op(binding.world,
                                             mutation.entity,
                                             mutation.collider));
      break;
    case DeferredMutationType::AddMeshComponent:
      note(binding.worldServices->add_mesh_component_op(binding.world,
                                                   mutation.entity,
                                                   mutation.meshComponent));
      break;
    case DeferredMutationType::AddNameComponent:
      note(binding.worldServices->add_name_component_op(binding.world,
                                                   mutation.entity,
                                                   mutation.nameComponent));
      break;
    case DeferredMutationType::AddLightComponent:
      note(binding.worldServices->add_light_component_op(binding.world,
                                                    mutation.entity,
                                                    mutation.lightComponent));
      break;
    case DeferredMutationType::RemoveLightComponent:
      note(binding.worldServices->remove_light_component_op(binding.world,
                                                       mutation.entity));
      break;
    case DeferredMutationType::AddScriptComponent:
      note(binding.worldServices->add_script_component_op(
          binding.world, mutation.entity,
          single_script_component(mutation.scriptPath)));
      break;
    case DeferredMutationType::RemoveScriptComponent:
      note(binding.worldServices->remove_script_component_op(
          binding.world, mutation.entity));
      break;
    case DeferredMutationType::AddPointLightComponent:
      note(binding.worldServices->add_point_light_component_op(
          binding.world, mutation.entity, mutation.pointLightComponent));
      break;
    case DeferredMutationType::RemovePointLightComponent:
      note(binding.worldServices->remove_point_light_component_op(
          binding.world, mutation.entity));
      break;
    case DeferredMutationType::AddSpotLightComponent:
      note(binding.worldServices->add_spot_light_component_op(
          binding.world, mutation.entity, mutation.spotLightComponent));
      break;
    case DeferredMutationType::RemoveSpotLightComponent:
      note(binding.worldServices->remove_spot_light_component_op(
          binding.world, mutation.entity));
      break;
    case DeferredMutationType::AddSpringArm:
      note(binding.worldServices->add_spring_arm_op(binding.world, mutation.entity,
                                               mutation.springArm));
      break;
    case DeferredMutationType::AddCameraComponent:
      note(binding.worldServices->add_camera_component_op(
          binding.world, mutation.entity, mutation.cameraComponent));
      break;
    case DeferredMutationType::RemoveCameraComponent:
      note(binding.worldServices->remove_camera_component_op(binding.world,
                                                        mutation.entity));
      break;
    case DeferredMutationType::AddTagSetComponent:
      note(binding.worldServices->add_tag_set_component_op(
          binding.world, mutation.entity, mutation.tagSetComponent));
      break;
    case DeferredMutationType::RemoveTagSetComponent:
      note(binding.worldServices->remove_tag_set_component_op(binding.world,
                                                         mutation.entity));
      break;
    case DeferredMutationType::AddCharacterController:
      note(binding.worldServices->add_character_controller_op(
          binding.world, mutation.entity, mutation.characterController));
      break;
    case DeferredMutationType::RemoveCharacterController:
      note(binding.worldServices->remove_character_controller_op(binding.world,
                                                            mutation.entity));
      break;
    }
  }

  {
    std::lock_guard<std::mutex> lock(g_deferredMutationMutex);
    const std::size_t appended = g_deferredMutationCount - count;
    for (std::size_t i = 0U; i < appended; ++i) {
      g_deferredMutations[i] = g_deferredMutations[count + i];
    }
    g_deferredMutationCount = appended;
  }

  if ((failedApplies > 0U) || (deadTargets > 0U) ||
      (staleEpochTargets > 0U)) {
    char buffer[192] = {};
    std::snprintf(buffer, sizeof(buffer),
                  "deferred mutation flush: %zu applies failed, %zu targets "
                  "already destroyed, %zu queued before a scene replacement "
                  "and dropped",
                  failedApplies, deadTargets, staleEpochTargets);
    core::log_message(core::LogLevel::Warning, "scripting", buffer);
  }
  return failedApplies + deadTargets + staleEpochTargets;
}

/// Clears queued deferred mutations without applying them.
void clear_deferred_mutations() noexcept {
  std::lock_guard<std::mutex> lock(g_deferredMutationMutex);
  g_deferredMutationCount = 0U;
}

} // namespace engine::scripting
