// Declares private deferred world-mutation helpers for scripting.

#pragma once

#include <cstddef>

#include "engine/scripting/services/service_types.h"
#include "engine/scripting/services/world_services.h"
#include "runtime_binding.h"

namespace engine::scripting {

/// Returns whether script-driven world mutations may run immediately:
/// scripts may create entities now and nothing holds the queue.
bool can_apply_mutations_now() noexcept;
/// Returns whether scripts may create entities now: the World is in its
/// mutation phase and no on_end_play dispatch is running. A hold does not
/// stop creation, because a hot-reload scope records creations instead of
/// staging them.
bool can_create_entities_now() noexcept;
/// Queues every world mutation instead of applying it until the matching
/// release_world_mutations. Holds nest. The hot-reload scope holds the
/// queue while it is open, and its commit flushes what was queued.
void hold_world_mutations() noexcept;
/// Ends one hold_world_mutations.
void release_world_mutations() noexcept;
/// Brackets an on_end_play dispatch, during which world mutations queue and
/// no entity is created, so destruction cannot reenter mid-iteration.
/// Nests.
void enter_end_play_dispatch() noexcept;
/// Ends one enter_end_play_dispatch.
void leave_end_play_dispatch() noexcept;
/// True while an on_end_play dispatch is running.
bool in_end_play_dispatch() noexcept;
/// Runs before the queue destroys an entity, whether the destroy applies
/// now or at a flush, so the entity's and its subtree's scripts see
/// on_end_play first.
using EntityDestroyHook = void (*)(runtime::World *world,
                                   runtime::Entity entity) noexcept;
/// Installs the destroy hook, or with null removes it. The entity script
/// bindings install theirs while a VM is configured; with none installed a
/// destroy runs no script. Main thread only.
void set_entity_destroy_hook(EntityDestroyHook hook) noexcept;
/// Queued mutations not yet flushed; the hot-reload scope truncates back
/// to this on rollback.
std::size_t deferred_mutation_count() noexcept;
/// Drops every queued mutation past `count`, oldest kept.
void truncate_deferred_mutations(std::size_t count) noexcept;
/// Applies the oldest `limit` queued mutations (all of them when fewer
/// are queued) and returns how many did not apply: a rejected write, a
/// target already destroyed, or one queued before a scene replacement.
/// Nothing applies outside the World's mutation phase; the queue then
/// waits for the next flush point and the count is zero.
std::size_t flush_deferred_mutations_prefix(std::size_t limit) noexcept;

/// Applies or queues entity destruction based on the current World phase.
bool apply_or_queue_destroy_entity(runtime::Entity entity) noexcept;

/// No registry row: the type is not a persistent component, or no runtime
/// is bound to say which row it is.
inline constexpr std::size_t kNoComponentType = static_cast<std::size_t>(-1);

/// The largest component a queued write carries. Every persistent type
/// fits except the script list, the script properties and a foliage
/// patch: the script list queues as its one path, and a write of the
/// others is refused with a logged reason rather than queue kilobytes in
/// every record.
inline constexpr std::size_t kMaxQueuedComponentBytes = 512U;

/// The registry row of the persistent component type REFLECT_TYPE named
/// `reflectedName` ("engine::runtime::Transform"), or kNoComponentType.
std::size_t component_type_index(const char *reflectedName) noexcept;

/// Applies or queues giving the entity the component of type `index` held
/// in `bytes` (its descriptor's size), replacing any it has, based on the
/// current World phase. wakeBody marks a transform write as a teleport:
/// the entity's own rigid body, if any, wakes once the write lands. The
/// body keeps its type, its velocity and its collisions, as a teleport
/// does in Jolt and Unity. False when the World refuses it now, when it
/// cannot queue, or when the type is larger than a queued write carries.
bool apply_or_queue_component_bytes(runtime::Entity entity, std::size_t index,
                                    const void *bytes,
                                    bool wakeBody) noexcept;

/// Applies or queues removing the entity's component of type `index`
/// based on the current World phase.
bool apply_or_queue_remove_component_at(runtime::Entity entity,
                                        std::size_t index) noexcept;

/// Reads the entity's component of type `index` through any pending
/// queued write: the value the newest queued write holds, nothing after a
/// queued removal or destruction, else the World's own. Read-modify-write
/// setters depend on it, or a later queued write would clobber an earlier
/// one with stale state. `out` holds `capacity` bytes, at least the type's.
bool latest_component_bytes(runtime::Entity entity, std::size_t index,
                            void *out, std::size_t capacity) noexcept;

/// The name REFLECT_TYPE gives each component type scripting writes by
/// type; a type without one cannot be written that way and fails to
/// compile.
template <typename T> struct ReflectedName;
#define ENGINE_SCRIPTING_REFLECTED_NAME(Type)                                  \
  template <> struct ReflectedName<runtime::Type> {                            \
    static constexpr const char *value = "engine::runtime::" #Type;            \
  };
ENGINE_SCRIPTING_REFLECTED_NAME(Transform)
ENGINE_SCRIPTING_REFLECTED_NAME(RigidBody)
ENGINE_SCRIPTING_REFLECTED_NAME(Collider)
ENGINE_SCRIPTING_REFLECTED_NAME(MeshComponent)
ENGINE_SCRIPTING_REFLECTED_NAME(NameComponent)
ENGINE_SCRIPTING_REFLECTED_NAME(LightComponent)
ENGINE_SCRIPTING_REFLECTED_NAME(PointLightComponent)
ENGINE_SCRIPTING_REFLECTED_NAME(SpotLightComponent)
ENGINE_SCRIPTING_REFLECTED_NAME(SpringArmComponent)
ENGINE_SCRIPTING_REFLECTED_NAME(CameraComponent)
ENGINE_SCRIPTING_REFLECTED_NAME(TagSetComponent)
ENGINE_SCRIPTING_REFLECTED_NAME(CharacterControllerComponent)
ENGINE_SCRIPTING_REFLECTED_NAME(ScriptComponent)
#undef ENGINE_SCRIPTING_REFLECTED_NAME

/// T's registry row, looked up once a runtime is bound and kept: the rows
/// are the registry's compile-time order. Main thread only.
template <typename T> std::size_t component_type_index_of() noexcept {
  static std::size_t index = kNoComponentType;
  if (index == kNoComponentType) {
    index = component_type_index(ReflectedName<T>::value);
  }
  return index;
}

/// apply_or_queue_component_bytes for a component held as its type. A
/// script setter's write is not a teleport; moving an entity goes through
/// apply_or_queue_transform.
template <typename T>
bool apply_or_queue_component(runtime::Entity entity,
                              const T &component) noexcept {
  static_assert(sizeof(T) <= kMaxQueuedComponentBytes);
  return apply_or_queue_component_bytes(
      entity, component_type_index_of<T>(), &component, false);
}

/// Applies or queues a transform update; `wakeBody` as for
/// apply_or_queue_component_bytes.
inline bool apply_or_queue_transform(runtime::Entity entity,
                                     const runtime::Transform &transform,
                                     bool wakeBody) noexcept {
  return apply_or_queue_component_bytes(
      entity, component_type_index_of<runtime::Transform>(), &transform,
      wakeBody);
}

/// apply_or_queue_remove_component_at for a type.
template <typename T>
bool apply_or_queue_remove_component(runtime::Entity entity) noexcept {
  return apply_or_queue_remove_component_at(entity,
                                            component_type_index_of<T>());
}

/// latest_component_bytes for a type.
template <typename T>
bool latest_component(runtime::Entity entity, T *out) noexcept {
  return latest_component_bytes(entity, component_type_index_of<T>(), out,
                                sizeof(T));
}

/// Gives the entity `component` now, bypassing the queue: for code that
/// already runs in the World's mutation phase, such as a spawn finishing
/// the entity it just created. False when the World refuses it.
template <typename T>
bool write_component_now(runtime::World *world, runtime::Entity entity,
                         const T &component) noexcept {
  const WorldServices *services = runtime_binding().worldServices;
  return (services != nullptr) && (services->write_component != nullptr) &&
         services->write_component(world, entity,
                                   component_type_index_of<T>(), &component);
}

/// Reads the entity's component from the World, ignoring the queue.
template <typename T>
bool read_component_now(runtime::World *world, runtime::Entity entity,
                        T *out) noexcept {
  const WorldServices *services = runtime_binding().worldServices;
  return (services != nullptr) && (services->read_component != nullptr) &&
         services->read_component(world, entity,
                                  component_type_index_of<T>(), out,
                                  sizeof(T));
}

/// Applies or queues replacing the entity's behaviours with the one script
/// at `scriptPath`, a path that fits ScriptBehaviour::scriptPath whole,
/// based on the current World phase.
bool apply_or_queue_script_component(runtime::Entity entity,
                                     const char *scriptPath) noexcept;

/// Clears queued deferred mutations without applying them.
void clear_deferred_mutations() noexcept;

} // namespace engine::scripting
