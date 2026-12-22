// Declares the menu row that shows a file or a folder in the system's file
// manager, which the project hub's and the Assets panel's menus share.

#pragma once

namespace engine::editor {

/// Draws "Show in File Manager" for the file or folder at `path`, greyed
/// out unless `enabled`. Choosing it opens that folder, or the one the file
/// is in; a folder that cannot be opened is logged. Main thread, inside a
/// menu or popup.
void show_in_file_manager_item(const char *path, bool enabled = true) noexcept;

} // namespace engine::editor
