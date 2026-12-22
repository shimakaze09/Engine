// The layout every settings window shares: a list of its pages down the
// left side and, beside it, the shown page under its title, with the
// headings that part a page's groups.
// Preferences and Project Settings are both built from it, so a setting is
// looked for the same way in either.

#pragma once

namespace engine::editor {

/// Starts the list of pages, whose rows are nav_row's. `id` names its
/// child window. Main thread, inside a window.
void begin_page_list(const char *id) noexcept;

/// Ends the list begin_page_list started.
void end_page_list() noexcept;

/// Starts the page beside the list, scrolling on its own when it is taller
/// than the window and no wider than a line of settings reads well at. `id`
/// names its child window; `title` heads it, or null when the page brings
/// its own headings. Main thread, inside a window.
void begin_page(const char *id, const char *title) noexcept;

/// Ends the page begin_page started.
void end_page() noexcept;

/// The heading over a page's next group, nearer to it than to the group
/// above. Main thread, inside a page.
void page_heading(const char *label) noexcept;

} // namespace engine::editor
