// The editor's dockable panels as one table: each one's window name, the
// console variable that shows it, its symbol, and its place in the default
// layout. The Window menu, the layout, the stored preferences, the focus
// tracking and the panels themselves read this table, so a panel that can
// be closed always has a way back and one that opens always has a place.

#pragma once

#include "editor_session.h"
#include "editor_symbols.h"

#include "imgui.h"

#include <cstddef>
#include <cstdint>

namespace engine::editor {

/// Where the default layout docks a panel.
enum class PanelPlace : std::uint8_t { Left, Centre, Right, Bottom };

/// One dockable panel.
struct PanelWindow final {
  /// The ImGui window's name, which its tab and its Window menu row show.
  const char *name = "";
  /// The bool console variable that shows it.
  const char *cvar = "";
  /// The console variable's help text.
  const char *help = "";
  Symbol symbol = Symbol::Count;
  PanelPlace place = PanelPlace::Centre;
  /// Whether the default layout shows it. A panel it does not show is a
  /// tool opened for a while, so its tab carries a close button.
  bool shownByDefault = true;
  /// Whether its content reaches the window's edges, as a view's image
  /// does.
  bool reachesEdges = false;
};

/// How many panels the table holds, one per EditorPanel.
inline constexpr std::size_t kEditorPanelCount =
    static_cast<std::size_t>(EditorPanel::Count);

/// `panel`'s row; the first row for EditorPanel::Count.
const PanelWindow &panel_window(EditorPanel panel) noexcept;

/// Registers every panel's console variable at its default; one that is
/// registered keeps its value. Called before the layout is read, since its
/// stored lines set them.
void register_panel_cvars() noexcept;

/// Whether `panel` is open, on screen or behind another tab.
bool panel_shown(EditorPanel panel) noexcept;
/// Whether `panel`'s contents are on screen: it is open and no other tab is
/// in front of it. As of the last frame drawn.
bool panel_on_screen(EditorPanel panel) noexcept;
/// Opens `panel` and brings its tab to the front on the next frame, with
/// the keyboard's focus.
void show_panel(EditorPanel panel) noexcept;
/// Closes `panel`; opening it again puts it back where it was.
void hide_panel(EditorPanel panel) noexcept;

/// Begins `panel`'s window, as ImGui::Begin. False, with the window ended
/// already, while the panel is closed or behind another tab; true leaves it
/// to be filled and ended with ImGui::End. A panel the layout has no place
/// for docks beside one of the same place. A right-click on its tab offers
/// to close it. Main thread, inside a frame.
bool begin_panel(EditorPanel panel,
                 ImGuiWindowFlags flags = ImGuiWindowFlags_None) noexcept;

/// Draws the dock space the panels dock into, over the room the bars
/// leave: the canvas, with a gap of it around and between the panels so
/// each reads as a card. Returns its id.
///
/// It is laid out by default when the layout file held none, or when
/// request_layout_reset asked for it: Entities at the left, the views in
/// the centre, the Inspector at the right and Assets with the Log below,
/// each wide enough for its contents at the UI scale. A layout built behind
/// the splash, at the splash's size, is built again once the main window
/// has its own. The view in front gets the focus on the first frame.
///
/// Its sizes, and the floating windows' and groups', open or closed, follow
/// the UI scale: when they are for another one, since the interface scale
/// changed, the window came to a display of another scale, or the last
/// session ended on one, each becomes as many times larger as its contents
/// did, so it shows what it showed. A window keeps its middle where the work
/// area has room for that; a side grows no larger than the most the default
/// layout gives one, so the views keep room. A size cut short by that is
/// remembered while the editor runs, and is back when the scale is.
///
/// Main thread, once a frame, after the bars and before the panels.
ImGuiID draw_dock_space() noexcept;

/// Gives the focus to the panel that asked for it this frame, bringing its
/// tab to the front: the one show_panel opened, or the view on the first
/// frame. Main thread, once a frame after every panel, when one opened in
/// this frame has its window.
void apply_panel_focus() noexcept;

/// Window > Reset Layout: the next frame opens the panels the default
/// layout shows, closes the others, and docks them all where it puts them.
void request_layout_reset() noexcept;

/// Places the next window, on its first use only, in the middle of the
/// work area at `size`, cut to fit it; a place or a size already asked for
/// stands. For a window that takes over for a while, such as Preferences.
/// Main thread, inside a frame.
void place_window_centred(ImVec2 size) noexcept;
/// Places the next window, on its first use only, at `size` against the
/// Inspector's left edge, over the view and clear of the Entities panel;
/// at the work area's right without an Inspector. A place or a size already
/// asked for stands. For an asset's editor, worked in beside the scene.
/// Main thread, inside a frame.
void place_window_beside_inspector(ImVec2 size) noexcept;

} // namespace engine::editor
