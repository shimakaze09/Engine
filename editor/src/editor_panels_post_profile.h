// Declares the Post Profile Editor panel: the display transform, exposure
// and colour grade of the open .postprofile asset.

#pragma once

namespace engine::editor {

/// Draws the dockable Post Profile Editor while an asset is open in it
/// (open_value_document on the session's postProfileEditor); a no-op while
/// none is. Main thread, inside the editor's frame.
void draw_post_profile_editor_panel() noexcept;

} // namespace engine::editor
