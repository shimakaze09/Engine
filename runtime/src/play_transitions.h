// Declares what a frame reads of the play state the editor keeps: the state
// itself, and each change of it since the last frame, in the order the
// author caused them; and how a run that ends in play ends its session.

#pragma once

#include <array>
#include <cstddef>
#include <cstdint>

#include "engine/runtime/editor_bridge.h"

namespace engine::runtime {

class World;

/// Whether a play session runs, and whether it is paused.
enum class LoopPlayState : std::uint8_t { Stopped, Playing, Paused };

/// The state `bridge` reports. A run with no editor (null) always plays.
LoopPlayState query_play_state(const EditorBridge *bridge) noexcept;

/// One frame's transitions, oldest first, in fixed storage.
struct FrameTransitions final {
  /// The most one frame takes. A bridge keeps its later ones for the next
  /// frame, so one that never runs dry cannot hold a frame open.
  static constexpr std::size_t kMaxPerFrame = 32U;

  std::array<PlayTransition, kMaxPerFrame> items{};
  std::size_t count = 0U;
};

/// Takes the transitions `bridge` recorded since the last frame. A bridge
/// that records none, as a host with no editor's is, contributes the net
/// change from `previous` to `current` when they differ, the most two
/// samples of the state can say: a Play and a Stop in one frame collapse
/// there.
FrameTransitions take_play_transitions(const EditorBridge *bridge,
                                       LoopPlayState previous,
                                       LoopPlayState current) noexcept;

/// Ends the play session of a run that ends with it in play or paused:
/// on_end_play reaches every behaviour that began, as at Stop. A play
/// recording takes the session's last state first, `tickIndex` ticks in, as
/// a replay reaches it, since the hooks may change `world`. The scripting
/// VM lives on until the teardown. Main thread, `world` in its Input phase.
void end_session_with_run(std::uint64_t tickIndex, const World &world) noexcept;

} // namespace engine::runtime
