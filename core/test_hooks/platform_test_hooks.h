// Puts a native event a suite built through the platform's own translation,
// and says whether the system gave the platform its gamepads.

#pragma once

#include "engine/core/platform_event.h"

namespace engine::core {

/// Translates one native event exactly as platform_poll_event does.
/// `native` in the result points at `nativeEvent`. False, with `outEvent`
/// untouched, for a null argument.
bool platform_translate_native_event(const void *nativeEvent,
                                     PlatformEvent *outEvent) noexcept;

/// True when the gamepad subsystem initialized with the platform; without
/// it no device is ever opened and the input layer sees only synthetic
/// events.
bool platform_gamepads_available() noexcept;

} // namespace engine::core
