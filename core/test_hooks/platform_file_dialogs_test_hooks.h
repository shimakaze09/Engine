// Lets a suite answer a file dialog in the user's place: a request then
// shows nothing, and the answer takes the way a native one does.

#pragma once

#include "engine/core/platform.h"

namespace engine::core {

/// While enabled, requests take a slot and a ticket but show nothing and
/// need no window. Each is then answered with
/// platform_answer_scripted_file_dialog. Main thread only.
void platform_set_scripted_file_dialogs(bool enabled) noexcept;

/// Answers such a request as the system would: a path is the user's
/// choice, null is a cancel. It goes through the same delivery as a native
/// answer, so it may be called from any thread. False when the ticket is
/// not an unanswered scripted request.
bool platform_answer_scripted_file_dialog(FileDialogTicket ticket,
                                          const char *path) noexcept;

} // namespace engine::core
