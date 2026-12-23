// The Log's toolbar (editor_panels_console.h draws it over the lines):
// Clear, the search, the level filter, the view toggles and the channel and
// session filters, fitted to the panel's width and height.

#pragma once

#include "editor_symbols.h"

#include <array>

namespace engine::editor {

struct ConsolePanelState;

/// One of the Log's view settings: a symbol on the toolbar, or a row behind
/// its filter button where it has no room for the symbol, and a row of
/// every right-click menu in the Log.
struct LogViewToggle final {
  /// The toolbar button's ImGui id.
  const char *id;
  Symbol symbol;
  const char *label;
  const char *tooltip;
  /// The setting itself, in the state the toggles were asked for.
  bool *on;
};

/// Collapse, Autoscroll and Pause over `console`, whose settings they point
/// into. Main thread.
std::array<LogViewToggle, 3>
log_view_toggles(ConsolePanelState &console) noexcept;

/// Draws the toolbar at the cursor: Clear, the search field, which grows
/// into what the row leaves, then the level filter as one segmented control
/// and the view toggles as symbols, as Unity's Console keeps its toolbar. A
/// panel too narrow for that gives the filters and toggles a second row,
/// unless that would leave less than `below` pixels under the toolbar: then
/// the levels read as symbols and, where that is not enough, the view
/// toggles move behind the filter button. Main thread, inside the Log's
/// window.
void draw_log_toolbar(ConsolePanelState &console, float below) noexcept;

} // namespace engine::editor
