// Facet's tooltips: ImGui's, with their text wrapped at a width that reads
// well, where ImGui draws a sentence as one line across the screen.

#pragma once

#include "imgui.h"

namespace engine::editor {

/// Shows a tooltip beside the pointer this frame, formatted as printf does,
/// replacing one shown earlier in the frame. Main thread, inside a frame.
void show_tooltip(const char *format, ...) noexcept IM_FMTARGS(1);

/// show_tooltip once the pointer rests on the last item, which may be
/// disabled. Main thread, inside a window.
void show_item_tooltip(const char *format, ...) noexcept IM_FMTARGS(1);

/// Adds a paragraph, formatted as printf does, under the tooltip shown
/// earlier in the frame, or shows it as one when none was. Main thread,
/// inside a frame.
void add_tooltip(const char *format, ...) noexcept IM_FMTARGS(1);

} // namespace engine::editor
