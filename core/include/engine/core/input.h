// The input system: carries device state (input_state.h), the action
// mapper (input_map.h) and touch through each frame from the platform's
// events, records and replays the fixed steps' input, and gives scripts
// their action and axis shorthand over the mapper.

#pragma once

#include <cstddef>
#include <cstdint>

#include "engine/core/input_map.h"
#include "engine/core/input_state.h"
#include "engine/core/platform.h"

namespace engine::core {

struct PlatformEvent;

// ----- Lifecycle -----------------------------------------------------------

bool initialize_input() noexcept;
/// Shuts down the owning system for input.
void shutdown_input() noexcept;

// Called once per frame around the platform event loop.
void begin_input_frame() noexcept;
/// Applies one platform event to key, mouse and gamepad state, then hands
/// it to the action mapper and touch. Every event the pump polls goes
/// through here unless the editor captured it.
void input_process_event(const PlatformEvent &event) noexcept;
/// Ends the requested operation or profiling range for input frame.
void end_input_frame() noexcept;

// ----- Recording and replay ------------------------------------------------
// Which step an event lands in follows its wall-clock timestamp, so the same
// key sequence can split differently across steps on two runs. The input log
// records what each step read instead -- its snapshot and the previous one
// the action mapper compares it with -- keyed by the step's tick, so a run
// replays step for step at any frame schedule. Replayed at one and at three
// steps a frame, a run recorded at three reaches the recorded
// World::state_hash at every tick both observe
// (engine_integration_input_replay).
//
// Only the step snapshots are recorded: what on_fixed_tick and the mapper
// read inside a step. Per-frame queries (on_tick, touch, the event bus)
// answer from the live devices during a replay, as they always do.
//
// The log is a versioned binary document (docs/architecture.md,
// "Serialization"). A recording streams through a fixed ring into a staged
// sibling temporary and replaces the destination only when it ends, so a
// recording that fails or is abandoned never touches an earlier log there.
// The pipeline ends both with the play session, whose ticks restart.

/// The one log revision this build reads and writes.
inline constexpr std::uint32_t kInputLogVersion = 1U;
/// Steps a recording holds in memory before it drains them to its staged
/// file, so a recorded step costs a copy and one step in this many a write.
/// Reaching it drains the ring; it limits nothing about the recording's
/// length.
inline constexpr std::size_t kInputLogRingCapacity = 256U;

/// What identifies one sealed log: its step count and the checksum its
/// footer carries, which covers every byte before it. A document that
/// names a log (a play recording's manifest) keeps this to tell that log
/// from any other written at the same path.
struct InputLogSeal final {
  std::uint64_t stepCount = 0U;
  std::uint64_t checksum = 0U;

  bool operator==(const InputLogSeal &) const noexcept = default;
};

/// Starts recording every fixed step to `path`. False, with nothing
/// changed, while a recording is open or when the staged file cannot be
/// created.
bool begin_input_recording(const char *path) noexcept;
/// Seals the recording and atomically replaces its destination, writing
/// the committed log's seal to `outSeal` when it is not null. False when
/// no recording is open or a write failed, which leaves the destination as
/// it was and `outSeal` untouched.
bool end_input_recording(InputLogSeal *outSeal = nullptr) noexcept;
/// True while a recording is open and has not failed.
bool input_recording_active() noexcept;

/// Loads the log at `path` and makes the steps read it from then on in
/// place of the recorded events, starting with the step whose tick is the
/// log's first. The whole log is validated before anything changes, then
/// held in memory and decoded a step at a time. A missing, truncated,
/// malformed or other-version log, or one too large to hold, is refused
/// with a logged reason and changes nothing, a replay already running
/// included. A step whose tick is not the log's next ends the replay with
/// an error. The live steps are still built from the events throughout, so
/// the steps after a replay read the live devices as if it had never run,
/// with no event lost. The loaded log's seal is written to `outSeal` when
/// it is not null and the replay starts.
bool begin_input_replay(const char *path,
                        InputLogSeal *outSeal = nullptr) noexcept;
/// Stops a replay; the next step reads the live devices.
void end_input_replay() noexcept;
/// True while a replay has steps left to give.
bool input_replay_active() noexcept;

// ----- Action Mappings -----------------------------------------------------
// The script-facing shorthand for the input mapper (input_map.h): one
// registry, so a name registered here is the action add_input_action,
// rebinding and the bindings document see. A binding the user persisted
// outranks the default a script registers here.

inline constexpr std::size_t kMaxActions = kMaxInputActions;
inline constexpr std::size_t kMaxAxes = kMaxInputAxes;

/// Registers a default binding for a named action: a key, and optionally a
/// mouse button (-1 for none). Registering the name again replaces the
/// default. False when the name is empty, too long or the mapper is full.
bool register_action(const char *name, KeyScancode key,
                     int mouseButton = -1) noexcept;
/// Whether the action is active this frame (is_mapped_action_down).
bool is_action_down(const char *name) noexcept;
/// Whether the action became active this frame (is_mapped_action_pressed).
bool is_action_pressed(const char *name) noexcept;
/// 1 when the action is active, else 0.
float action_value(const char *name) noexcept;

/// Registers a default negative/positive key pair for a named axis.
bool register_axis(const char *name, KeyScancode negativeKey,
                   KeyScancode positiveKey) noexcept;
/// The axis value in [-1, 1] (mapped_axis_value).
float axis_value(const char *name) noexcept;

// Clears run-scoped gameplay registrations — script-registered actions and
// axes plus the action/touch callback tables that carry script-owned
// userData — while keeping device state and the persisted bindings.
// EnginePipeline::teardown calls it so no binding outlives its run.
void clear_gameplay_bindings() noexcept;

// Introspection: live action/axis registrations. Exercised by the
// pipeline-teardown regression; a correct teardown drains both to zero.
std::size_t gameplay_action_count() noexcept;
/// Live axis registrations (see gameplay_action_count).
std::size_t gameplay_axis_count() noexcept;

} // namespace engine::core
