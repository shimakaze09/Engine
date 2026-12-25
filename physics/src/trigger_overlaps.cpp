// Implements tracking trigger overlaps across a collision step
// (trigger_overlaps.h).

#include "trigger_overlaps.h"

#include "engine/core/logging.h"
#include "engine/physics/physics_payloads.h"

#include <algorithm>
#include <cstddef>

namespace engine::physics {

namespace {

/// True when a body can move at all: dynamic (awake or asleep) or
/// kinematic. A collider with no body, or a static body, cannot.
bool body_can_move(const RigidBody *body) noexcept {
  return (body != nullptr) && (body_type(*body) != BodyType::Static);
}

/// Orders overlaps by entity identity: trigger first, then other, each by
/// index and then generation.
bool trigger_overlap_less(const TriggerOverlap &a,
                          const TriggerOverlap &b) noexcept {
  if (a.trigger.index != b.trigger.index) {
    return a.trigger.index < b.trigger.index;
  }
  if (a.trigger.generation != b.trigger.generation) {
    return a.trigger.generation < b.trigger.generation;
  }
  if (a.other.index != b.other.index) {
    return a.other.index < b.other.index;
  }
  return a.other.generation < b.other.generation;
}

/// Appends one begin or end event to the rendered frame's buffer. The
/// buffer holds every event the pipeline's step cap can produce; a caller
/// that steps without ever draining is told once.
void append_trigger_event(PhysicsContext &context, PhysicsShapeStore &store,
                          const TriggerOverlap &overlap,
                          bool entered) noexcept {
  if (store.frameTriggerEventCount >= kMaxTriggerFrameEvents) {
    if (!context.triggerEventBufferFullReported) {
      context.triggerEventBufferFullReported = true;
      core::log_message(core::LogLevel::Warning, "physics",
                        "trigger event buffer full: events were stepped "
                        "past without a dispatch draining them, and the "
                        "newest are dropped");
    }
    return;
  }
  const std::size_t slot = store.frameTriggerEventCount;
  store.frameTriggerEventPairs[slot * 2U] = overlap.trigger;
  store.frameTriggerEventPairs[(slot * 2U) + 1U] = overlap.other;
  store.frameTriggerEventEntered[slot] = entered ? 1U : 0U;
  ++store.frameTriggerEventCount;
}

} // namespace

void note_trigger_overlap(ResolveScratch &scratch, const TriggerSide &a,
                          const TriggerSide &b) noexcept {
  if ((a.collider.isTrigger && b.collider.isTrigger) ||
      (!body_can_move(a.body) && !body_can_move(b.body)) ||
      !collider_geometries_overlap(a.geometry, b.geometry)) {
    return;
  }
  if (scratch.stepTriggerOverlapCount >= kMaxTriggerOverlaps) {
    scratch.stepTriggerOverflow = true;
    return;
  }
  TriggerOverlap &overlap =
      scratch.stepTriggerOverlaps[scratch.stepTriggerOverlapCount];
  overlap.trigger = a.collider.isTrigger ? a.entity : b.entity;
  overlap.other = a.collider.isTrigger ? b.entity : a.entity;
  ++scratch.stepTriggerOverlapCount;
}

void commit_trigger_overlaps(PhysicsContext &context,
                             ResolveScratch &scratch) noexcept {
  PhysicsShapeStore *const store = context.shapeStore.get();
  if (store == nullptr) {
    return;
  }
  if (scratch.stepTriggerOverflow) {
    if (!context.triggerOverlapOverflowActive) {
      context.triggerOverlapOverflowActive = true;
      ++context.triggerOverlapOverflowEpisodes;
      core::log_message(core::LogLevel::Warning, "physics",
                        "more trigger overlaps than kMaxTriggerOverlaps; "
                        "trigger events wait until the count falls");
    }
    return;
  }
  context.triggerOverlapOverflowActive = false;

  TriggerOverlap *const current = scratch.stepTriggerOverlaps.data();
  const std::size_t currentCount = scratch.stepTriggerOverlapCount;
  std::sort(current, current + currentCount, &trigger_overlap_less);
  const TriggerOverlap *const previous = store->triggerOverlaps.data();
  const std::size_t previousCount = store->triggerOverlapCount;

  for (std::size_t i = 0U; i < previousCount; ++i) {
    if (!std::binary_search(current, current + currentCount, previous[i],
                            &trigger_overlap_less)) {
      append_trigger_event(context, *store, previous[i], false);
    }
  }
  for (std::size_t i = 0U; i < currentCount; ++i) {
    if (!std::binary_search(previous, previous + previousCount, current[i],
                            &trigger_overlap_less)) {
      append_trigger_event(context, *store, current[i], true);
    }
  }
  std::copy(current, current + currentCount, store->triggerOverlaps.begin());
  store->triggerOverlapCount = currentCount;
}

} // namespace engine::physics
