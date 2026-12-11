// The editor window's chrome in Facet: one top bar holding the menus, the
// play controls centred in a capsule with the simulation speed, and the
// document chip (its Save button shown only while there are unsaved
// changes), the agent link and Preferences on the right.

#pragma once

namespace engine::editor {

/// Draws the top bar as ImGui's main menu bar, then the document prompts
/// its menus open. Its height comes off the main viewport's work area, so
/// the dock space below starts under it. Once per frame while a project
/// is open; main thread.
void draw_top_bar() noexcept;

} // namespace engine::editor
