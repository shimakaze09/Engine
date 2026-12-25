// The frame pipeline's input stage: pumping a frame's platform events
// through the editor, if one is attached, into gameplay input, then
// putting the cursor where the game's focus says it belongs.

#pragma once

#include <cstdint>

namespace engine::core {
struct PlatformEvent;
} // namespace engine::core

namespace engine::runtime {

struct EditorBridge;

/// Result of routing one platform input event through editor capture.
enum class InputEventRoute : std::uint8_t {
  Gameplay = 0,
  EditorCaptured,
  QuitRequested,
};

/// Lets the editor process one platform event before deciding whether
/// gameplay input should see it.
InputEventRoute
process_editor_input_event(const EditorBridge *bridge,
                           const core::PlatformEvent &event) noexcept;

/// Pumps this frame's platform events through the editor, if one is
/// attached, into gameplay input, and applies the game's cursor mode for
/// the focus that leaves. Requests the platform's quit for a quit among
/// them that the editor does not hold back. Main thread only, once per
/// frame, before anything reads input.
void pump_frame_input() noexcept;

} // namespace engine::runtime
