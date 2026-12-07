// Declares the frame pipeline's input stage (frame_input.cpp).

#pragma once

namespace engine::runtime {

/// Pumps this frame's platform events through the editor, if one is
/// attached, into gameplay input, and applies the game's cursor mode for
/// the focus that leaves. True when the events held a quit that should end
/// the run; the platform's quit has then been requested. Main thread only,
/// once per frame, before anything reads input.
bool pump_frame_input() noexcept;

} // namespace engine::runtime
