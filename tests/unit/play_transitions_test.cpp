// Checks what a frame reads of the editor's play state (play_transitions.h):
// - a run with no editor plays, and a bridge's playing and paused answers
//   map to their states, playing first;
// - a bridge that records its transitions hands over every one, in order,
//   whatever the two sampled states say, and those past one frame's room
//   wait for the next frame;
// - a bridge that records none, and a run with no editor, contribute the
//   net change between the two states, and nothing when they agree.

#include "play_transitions.h"

#include <cstddef>

#include "../test_harness.h"

namespace {

using namespace engine::runtime;

engine::tests::TestContext g_tests;
bool g_playing = false;
bool g_paused = false;

bool is_playing() noexcept { return g_playing; }
bool is_paused() noexcept { return g_paused; }

/// What the recording bridge still holds: g_total transitions, cycling
/// through the four kinds.
std::size_t g_next = 0U;
std::size_t g_total = 0U;

constexpr PlayTransition kCycle[] = {
    PlayTransition::Start, PlayTransition::Pause, PlayTransition::Resume,
    PlayTransition::Stop};

bool consume(PlayTransition *out) noexcept {
  if (g_next == g_total) {
    return false;
  }
  *out = kCycle[g_next % 4U];
  ++g_next;
  return true;
}

void check_states() noexcept {
  g_tests.check(query_play_state(nullptr) == LoopPlayState::Playing,
                "a run with no editor plays");
  EditorBridge bridge{};
  g_tests.check(query_play_state(&bridge) == LoopPlayState::Stopped,
                "a bridge that answers nothing is stopped");
  bridge.is_playing = &is_playing;
  bridge.is_paused = &is_paused;
  g_paused = true;
  g_tests.check(query_play_state(&bridge) == LoopPlayState::Paused,
                "a paused bridge is paused");
  g_playing = true;
  g_tests.check(query_play_state(&bridge) == LoopPlayState::Playing,
                "playing is asked first");
  g_playing = false;
  g_paused = false;
  g_tests.check(query_play_state(&bridge) == LoopPlayState::Stopped,
                "neither is stopped");
}

/// Whether `taken` holds the cycle's transitions `first` to `first + count`.
bool holds_cycle(const FrameTransitions &taken, std::size_t first,
                 std::size_t count) noexcept {
  bool ok = taken.count == count;
  for (std::size_t i = 0U; ok && (i < count); ++i) {
    ok = taken.items[i] == kCycle[(first + i) % 4U];
  }
  return ok;
}

void check_recorded() noexcept {
  EditorBridge bridge{};
  bridge.consume_play_transition = &consume;
  const auto take = [&bridge]() noexcept {
    return take_play_transitions(&bridge, LoopPlayState::Playing,
                                 LoopPlayState::Playing);
  };
  g_tests.check(take().count == 0U, "an empty record contributes nothing");
  g_next = 0U;
  g_total = 5U;
  g_tests.check(holds_cycle(take(), 0U, 5U),
                "every recorded transition is taken, oldest first");
  g_tests.check(take_play_transitions(&bridge, LoopPlayState::Stopped,
                                      LoopPlayState::Playing)
                        .count == 0U,
                "a bridge that records is never second-guessed");

  constexpr std::size_t kRoom = FrameTransitions::kMaxPerFrame;
  g_next = 0U;
  g_total = kRoom + 3U;
  g_tests.check(holds_cycle(take(), 0U, kRoom), "one frame takes its room");
  g_tests.check(holds_cycle(take(), kRoom, 3U),
                "the rest wait for the next frame");
}

void check_net_change() noexcept {
  using State = LoopPlayState;
  struct Change final {
    State from;
    State to;
    PlayTransition expected;
  };
  constexpr Change kChanges[] = {
      {State::Stopped, State::Playing, PlayTransition::Start},
      {State::Paused, State::Playing, PlayTransition::Resume},
      {State::Playing, State::Paused, PlayTransition::Pause},
      {State::Stopped, State::Paused, PlayTransition::Pause},
      {State::Playing, State::Stopped, PlayTransition::Stop},
      {State::Paused, State::Stopped, PlayTransition::Stop}};
  const EditorBridge silent{};
  for (const Change &change : kChanges) {
    const FrameTransitions taken =
        take_play_transitions(&silent, change.from, change.to);
    g_tests.check((taken.count == 1U) && (taken.items[0] == change.expected),
                  "a silent bridge contributes the net change");
  }
  for (const State state : {State::Stopped, State::Playing, State::Paused}) {
    g_tests.check(take_play_transitions(&silent, state, state).count == 0U,
                  "an unchanged state contributes nothing");
  }
  g_tests.check(
      take_play_transitions(nullptr, State::Playing, State::Playing).count ==
          0U,
      "a run with no editor contributes nothing");
}

} // namespace

int main() {
  check_states();
  check_recorded();
  check_net_change();
  return g_tests.finish("play_transitions");
}
