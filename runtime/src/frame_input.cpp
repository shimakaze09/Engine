// The frame's input stage: pumps the platform's events, lets an attached
// editor take the ones meant for it and feeds the rest to gameplay input,
// then puts the cursor where the game's focus says it belongs. The frame
// pipeline calls pump_frame_input first in every frame.

#include "frame_input.h"

#include "engine/core/game_cursor.h"
#include "engine/core/input.h"
#include "engine/core/platform.h"
#include "engine/core/platform_event.h"
#include "engine/runtime/editor_bridge.h"
#include "engine/runtime/engine_pipeline.h"

namespace engine::runtime {

/// Lets the editor process one native event before deciding whether gameplay
/// input should see it.
InputEventRoute process_editor_input_event(const EditorBridge *bridge,
                                           const core::PlatformEvent &event) noexcept {
  if ((bridge != nullptr) && (bridge->process_event != nullptr)) {
    bridge->process_event(event);
  }

  using Kind = core::PlatformEventKind;
  if (event.kind == Kind::Quit) {
    return InputEventRoute::QuitRequested;
  }

  const bool keyboardEvent =
      (event.kind == Kind::KeyDown) || (event.kind == Kind::KeyUp) ||
      (event.kind == Kind::TextInput) || (event.kind == Kind::TextEditing);
  const bool mouseEvent =
      (event.kind == Kind::MouseMove) ||
      (event.kind == Kind::MouseButtonDown) ||
      (event.kind == Kind::MouseButtonUp) || (event.kind == Kind::MouseWheel);
  const bool captureKeyboard = (bridge != nullptr) &&
                               (bridge->wants_capture_keyboard != nullptr) &&
                               bridge->wants_capture_keyboard();
  const bool captureMouse = (bridge != nullptr) &&
                            (bridge->wants_capture_mouse != nullptr) &&
                            bridge->wants_capture_mouse();

  if ((keyboardEvent && captureKeyboard) || (mouseEvent && captureMouse)) {
    return InputEventRoute::EditorCaptured;
  }

  return InputEventRoute::Gameplay;
}

bool pump_frame_input() noexcept {
  bool quitRequested = false;
  core::begin_input_frame();

  const EditorBridge *bridge = editor_bridge();

  core::PlatformEvent event{};
  while (core::platform_poll_event(&event)) {
    const InputEventRoute route =
        process_editor_input_event(bridge, event);
    if (route == InputEventRoute::QuitRequested) {
      // The editor gets a chance to defer the quit behind its own
      // unsaved-change confirm flow; a null hook or a bound-but-clean
      // document both proceed immediately.
      const bool proceedNow = (bridge == nullptr) ||
                              (bridge->handle_quit_request == nullptr) ||
                              bridge->handle_quit_request();
      if (proceedNow) {
        // A quit that ends a live play session dispatches on_end_play
        // exactly like editor Stop and
        // scene transitions. The editor's quit hook has already routed
        // through the Stop flow (play state reads Stopped here, and
        // stage_play_transitions dispatches later this frame); only a
        // still-playing session — standalone runtime, or a bridge with no
        // stop routing — takes this direct dispatch.
        // A still-playing session ends in stage_play_transitions, as a
        // Stop: the end hooks run there and no tick, physics step or
        // collision callback of the session follows them.
        quitRequested = true;
        core::request_platform_quit();
      }
      continue;
    }
    if (route == InputEventRoute::EditorCaptured) {
      continue;
    }

    core::input_process_event(event);
  }

  core::end_input_frame();
  // The game's cursor follows its focus as it stands after this frame's
  // events: a focus lost in them frees the cursor before any script runs.
  core::apply_game_cursor_mode(game_has_focus(bridge));
  return quitRequested;
}

} // namespace engine::runtime
