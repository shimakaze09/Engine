// Implements the play state and transitions a frame reads, and the end of a
// session with its run (play_transitions.h).

#include "play_transitions.h"

#include "engine/runtime/play_recording.h"
#include "engine/scripting/scripting.h"

namespace engine::runtime {

namespace {

PlayTransition net_transition(LoopPlayState previous,
                              LoopPlayState current) noexcept {
  if (current == LoopPlayState::Stopped) {
    return PlayTransition::Stop;
  }
  if (current == LoopPlayState::Paused) {
    return PlayTransition::Pause;
  }
  return (previous == LoopPlayState::Paused) ? PlayTransition::Resume
                                             : PlayTransition::Start;
}

} // namespace

LoopPlayState query_play_state(const EditorBridge *bridge) noexcept {
  if (bridge == nullptr) {
    return LoopPlayState::Playing;
  }
  if ((bridge->is_playing != nullptr) && bridge->is_playing()) {
    return LoopPlayState::Playing;
  }
  if ((bridge->is_paused != nullptr) && bridge->is_paused()) {
    return LoopPlayState::Paused;
  }
  return LoopPlayState::Stopped;
}

FrameTransitions take_play_transitions(const EditorBridge *bridge,
                                       LoopPlayState previous,
                                       LoopPlayState current) noexcept {
  FrameTransitions taken{};
  if ((bridge != nullptr) && (bridge->consume_play_transition != nullptr)) {
    PlayTransition drained{};
    while ((taken.count < taken.items.size()) &&
           bridge->consume_play_transition(&drained)) {
      taken.items[taken.count] = drained;
      ++taken.count;
    }
  } else if (current != previous) {
    taken.items[0] = net_transition(previous, current);
    taken.count = 1U;
  }
  return taken;
}

void end_session_with_run(std::uint64_t tickIndex,
                          const World &world) noexcept {
  observe_play_checkpoint(tickIndex, world);
  scripting::dispatch_entity_scripts_end();
}

} // namespace engine::runtime
