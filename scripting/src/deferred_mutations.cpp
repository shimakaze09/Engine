// Owns deferred world-mutation queueing for the scripting module: every
// script write, removal and destruction, applied now in the World's
// mutation phase or queued for its next flush point. Components are
// addressed by their registry row, so one record shape carries every
// persistent type and no type has a path of its own.

#include "deferred_mutations.h"

#include "engine/core/logging.h"
#include "engine/core/reflect.h"
#include "engine/core/string_util.h"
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

/// What a queued record does.
enum class DeferredMutationType : std::uint8_t {
  DestroyEntity,
  WriteComponent,
  RemoveComponent,
  // The one script add_script_component sets, carried as its path: the
  // whole behaviour list is twice what a record holds.
  SetScript,
};

static_assert(math::ScriptBehaviour::kMaxPathLength < kMaxQueuedComponentBytes,
              "a queued script path must fit a record's bytes");

struct DeferredMutation final {
  DeferredMutationType type = DeferredMutationType::DestroyEntity;
  runtime::Entity entity{};
  /// The registry row a write or removal addresses.
  std::size_t component = kNoComponentType;
  // A script transform write is a teleport: the moved body wakes, so a
  // sleeper taken somewhere new never hangs there asleep.
  bool wakeBody = false;
  // World content epoch at queue time. A scene replacement assigns a fresh
  // World over the live one and restarts entity generations, so the new
  // scene's entity at the same index carries the same {index, generation}
  // and is_alive alone cannot tell it from the queued target; the epoch
  // is the identity that changes.
  std::uint32_t contentEpoch = 0U;
  /// A write's component, or SetScript's NUL-terminated path.
  alignas(std::max_align_t) std::byte bytes[kMaxQueuedComponentBytes] = {};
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

/// Type `index`'s descriptor, or null when no runtime is bound or the row
/// is unknown.
const core::TypeDescriptor *component_descriptor(std::size_t index) noexcept {
  const WorldServices *services = runtime_binding().worldServices;
  const char *sceneKey = nullptr;
  const core::TypeDescriptor *descriptor = nullptr;
  if (!runtime_bound() || (services->component_type_at == nullptr) ||
      !services->component_type_at(index, &sceneKey, &descriptor)) {
    return nullptr;
  }
  return descriptor;
}

/// Makes `out` the behaviour list holding only `scriptPath`, enabled;
/// false when the path does not fit whole, since a cut path names
/// another script.
bool single_script_component(const char *scriptPath,
                             runtime::ScriptComponent *out) noexcept {
  *out = runtime::ScriptComponent{};
  return core::copy_string_strict(out->behaviours[0].scriptPath,
                                  sizeof(out->behaviours[0].scriptPath),
                                  scriptPath);
}

/// Writes the component now, then wakes the entity's own rigid body after
/// a teleport that landed.
bool apply_write(const ScriptingRuntimeBinding &binding,
                 runtime::Entity entity, std::size_t index, const void *bytes,
                 bool wakeBody) noexcept {
  if (!binding.worldServices->write_component(binding.world, entity, index,
                                              bytes)) {
    return false;
  }
  if (wakeBody && (binding.physicsServices->wake_body != nullptr)) {
    binding.physicsServices->wake_body(binding.world, entity);
  }
  return true;
}

/// Gives the entity the one script at `scriptPath` now.
bool apply_set_script(const ScriptingRuntimeBinding &binding,
                      runtime::Entity entity, std::size_t index,
                      const char *scriptPath) noexcept {
  runtime::ScriptComponent component{};
  return single_script_component(scriptPath, &component) &&
         binding.worldServices->write_component(binding.world, entity, index,
                                                &component);
}

/// Pending-read outcome: nothing queued, a queued value, or a queued
/// removal or destruction that invalidates the component.
enum class PendingRead : std::uint8_t { None, Value, Removed };

/// Finds the newest queued record deciding the entity's component of type
/// `index`; a queued destroy or removal wins over older writes so setters
/// cannot resurrect the component. Records queued against an earlier
/// content epoch belong to a replaced scene and are invisible here,
/// exactly as the flush will drop them.
PendingRead find_pending(runtime::Entity entity, std::size_t index,
                         DeferredMutation *out) noexcept {
  const std::uint32_t liveEpoch = bound_world_content_epoch();
  std::lock_guard<std::mutex> lock(g_deferredMutationMutex);
  for (std::size_t i = g_deferredMutationCount; i > 0U; --i) {
    const DeferredMutation &mutation = g_deferredMutations[i - 1U];
    if (!(mutation.entity == entity) || (mutation.contentEpoch != liveEpoch)) {
      continue;
    }
    if (mutation.type == DeferredMutationType::DestroyEntity) {
      return PendingRead::Removed;
    }
    if (mutation.component != index) {
      continue;
    }
    if (mutation.type == DeferredMutationType::RemoveComponent) {
      return PendingRead::Removed;
    }
    *out = mutation;
    return PendingRead::Value;
  }
  return PendingRead::None;
}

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

std::size_t component_type_index(const char *reflectedName) noexcept {
  const WorldServices *services = runtime_binding().worldServices;
  if ((reflectedName == nullptr) || !runtime_bound() ||
      (services->component_type_count == nullptr)) {
    return kNoComponentType;
  }
  const std::size_t count = services->component_type_count();
  for (std::size_t i = 0U; i < count; ++i) {
    const core::TypeDescriptor *descriptor = component_descriptor(i);
    if ((descriptor != nullptr) && (descriptor->name != nullptr) &&
        (std::strcmp(descriptor->name, reflectedName) == 0)) {
      return i;
    }
  }
  return kNoComponentType;
}

/// Immediate destroys fire on_end_play for the subtree first.
bool apply_or_queue_destroy_entity(runtime::Entity entity) noexcept {
  const ScriptingRuntimeBinding &binding = runtime_binding();
  if (!runtime_bound()) {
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

bool apply_or_queue_component_bytes(runtime::Entity entity, std::size_t index,
                                    const void *bytes,
                                    bool wakeBody) noexcept {
  const ScriptingRuntimeBinding &binding = runtime_binding();
  const core::TypeDescriptor *descriptor = component_descriptor(index);
  if ((descriptor == nullptr) || (bytes == nullptr)) {
    return false;
  }
  // Refused whatever the phase, so a write never works in one hook and
  // fails in another.
  if (descriptor->size > kMaxQueuedComponentBytes) {
    char message[160] = {};
    std::snprintf(message, sizeof(message),
                  "%s is %zu bytes, more than a script write carries (%zu)",
                  descriptor->name, descriptor->size, kMaxQueuedComponentBytes);
    core::log_message(core::LogLevel::Error, "scripting", message);
    return false;
  }

  if (can_apply_mutations_now()) {
    return apply_write(binding, entity, index, bytes, wakeBody);
  }

  DeferredMutation mutation{};
  mutation.type = DeferredMutationType::WriteComponent;
  mutation.entity = entity;
  mutation.component = index;
  mutation.wakeBody = wakeBody;
  std::memcpy(mutation.bytes, bytes, descriptor->size);
  return queue_deferred_mutation(mutation);
}

bool apply_or_queue_remove_component_at(runtime::Entity entity,
                                        std::size_t index) noexcept {
  const ScriptingRuntimeBinding &binding = runtime_binding();
  if (component_descriptor(index) == nullptr) {
    return false;
  }

  if (can_apply_mutations_now()) {
    return binding.worldServices->remove_component(binding.world, entity,
                                                   index);
  }

  DeferredMutation mutation{};
  mutation.type = DeferredMutationType::RemoveComponent;
  mutation.entity = entity;
  mutation.component = index;
  return queue_deferred_mutation(mutation);
}

bool latest_component_bytes(runtime::Entity entity, std::size_t index,
                            void *out, std::size_t capacity) noexcept {
  const ScriptingRuntimeBinding &binding = runtime_binding();
  const core::TypeDescriptor *descriptor = component_descriptor(index);
  if ((descriptor == nullptr) || (out == nullptr) ||
      (capacity < descriptor->size)) {
    return false;
  }
  DeferredMutation pending{};
  switch (find_pending(entity, index, &pending)) {
  case PendingRead::Value:
    if (pending.type == DeferredMutationType::SetScript) {
      runtime::ScriptComponent component{};
      if (!single_script_component(
              reinterpret_cast<const char *>(pending.bytes), &component)) {
        return false;
      }
      std::memcpy(out, &component, sizeof(component));
    } else {
      std::memcpy(out, pending.bytes, descriptor->size);
    }
    return true;
  case PendingRead::Removed:
    return false;
  case PendingRead::None:
    break;
  }
  return binding.worldServices->read_component(binding.world, entity, index,
                                               out, capacity);
}

bool apply_or_queue_script_component(runtime::Entity entity,
                                     const char *scriptPath) noexcept {
  const ScriptingRuntimeBinding &binding = runtime_binding();
  const std::size_t index = component_type_index_of<runtime::ScriptComponent>();
  if ((index == kNoComponentType) || (scriptPath == nullptr)) {
    return false;
  }
  const std::size_t length = std::strlen(scriptPath);
  if (length > math::ScriptBehaviour::kMaxPathLength) {
    return false;
  }

  if (can_apply_mutations_now()) {
    return apply_set_script(binding, entity, index, scriptPath);
  }

  DeferredMutation mutation{};
  mutation.type = DeferredMutationType::SetScript;
  mutation.entity = entity;
  mutation.component = index;
  std::memcpy(mutation.bytes, scriptPath, length);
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

namespace {

/// Applies one queued record now; false when the World refused it.
bool apply_queued(const ScriptingRuntimeBinding &binding,
                  const DeferredMutation &mutation) noexcept {
  switch (mutation.type) {
  case DeferredMutationType::DestroyEntity:
    before_destroy(binding.world, mutation.entity);
    return binding.worldServices->destroy_entity_op(binding.world,
                                                    mutation.entity);
  case DeferredMutationType::WriteComponent:
    return apply_write(binding, mutation.entity, mutation.component,
                       mutation.bytes, mutation.wakeBody);
  case DeferredMutationType::RemoveComponent:
    return binding.worldServices->remove_component(
        binding.world, mutation.entity, mutation.component);
  case DeferredMutationType::SetScript:
    return apply_set_script(binding, mutation.entity, mutation.component,
                            reinterpret_cast<const char *>(mutation.bytes));
  }
  return false;
}

} // namespace

std::size_t flush_deferred_mutations_prefix(std::size_t limit) noexcept {
  const ScriptingRuntimeBinding &binding = runtime_binding();
  if (!runtime_bound() || !can_apply_mutations_now()) {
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
  for (std::size_t i = 0U; i < count; ++i) {
    DeferredMutation mutation{};
    {
      std::lock_guard<std::mutex> lock(g_deferredMutationMutex);
      mutation = g_deferredMutations[i];
    }
    if (mutation.contentEpoch != liveEpoch) {
      ++staleEpochTargets;
    } else if (!is_deferred_entity_current(binding.world, mutation.entity)) {
      ++deadTargets;
    } else if (!apply_queued(binding, mutation)) {
      ++failedApplies;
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
