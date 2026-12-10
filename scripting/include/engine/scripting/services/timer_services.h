// The World's timers as scripting's timer bindings reach them.

#pragma once

#include "engine/scripting/services/service_types.h"

namespace engine::scripting {

/// Timer slots the World's timer manager holds; the runtime asserts it.
constexpr std::size_t kMaxTimerSlots = 256U;

/// Callback a runtime timer fires with its own id.
using TimerCallbackFn = void (*)(std::uint32_t timerId,
                                 void *userData) noexcept;

/// Timer operations the runtime provides to scripting; null until bound.
struct TimerServices {
  // Timers, owned by the World. Ids are opaque and 0 is invalid; a slot is
  // the generation-matching storage index of an id, kMaxTimerSlots when
  // the id no longer names a live timer.
  std::uint32_t (*timer_set)(runtime::World *world, float seconds, bool repeat,
                             TimerCallbackFn callback,
                             void *userData) noexcept = nullptr;
  void (*timer_cancel)(runtime::World *world,
                       std::uint32_t timerId) noexcept = nullptr;
  std::size_t (*timer_slot_for_id)(runtime::World *world,
                                   std::uint32_t timerId) noexcept = nullptr;
  bool (*timer_slot_state)(runtime::World *world, std::size_t slot,
                           bool *outRepeat, bool *outActive) noexcept = nullptr;
  void (*timer_clear)(runtime::World *world) noexcept = nullptr;

  // Coming due and firing are separate. The pipeline advances the
  // World's timers once per fixed step and dispatches once per frame, so
  // when a timer comes due is simulation time rather than frame rate;
  // this advance entry exists for callers outside the fixed step that
  // step a world by hand.
  std::size_t (*timer_advance)(runtime::World *world,
                               float deltaSeconds) noexcept = nullptr;

  // Runs the callbacks of the timers an advance marked as due. No delta:
  // coming due was already decided, and this only dispatches it.
  std::size_t (*timer_dispatch)(runtime::World *world) noexcept = nullptr;
};

} // namespace engine::scripting
