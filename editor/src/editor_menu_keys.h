// Declares how an open menu, popup or dialog answers the keyboard: Escape
// closes a menu, the arrow keys move through what is open and Enter picks,
// as the system's own menus do.

#pragma once

namespace engine::editor {

/// Runs ImGui's keyboard navigation while a popup is open, and only then:
/// with none open the arrow keys, Space and Enter belong to the panel in
/// use and to the editor's shortcuts, and no panel's item is outlined as if
/// a key had reached it. Call once a frame before ImGui::NewFrame, with the
/// ImGui context current. Main thread.
void update_menu_keys() noexcept;

} // namespace engine::editor
