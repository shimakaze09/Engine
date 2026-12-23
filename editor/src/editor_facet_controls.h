// Facet's shared controls: the symbol button every toolbar is built from,
// the raised capsule that groups a few of them, the section header every
// collapsible section uses, the dashed button that adds to a list and what
// a panel with nothing to show says, drawn from the theme's tokens so the
// window chrome, the Scene view and the panels look alike. A label and its
// value on a row are editor_facet_properties'.

#pragma once

#include "editor_symbols.h"
#include "editor_theme.h"

#include <cstddef>
#include <cstdint>

#include "imgui.h"

namespace engine::editor {

/// One symbol button. A toggle that is on fills with the soft accent and
/// draws its symbol in the accent's text colour; a primary button (Play)
/// draws its symbol in that colour at rest too. A disabled button draws
/// faint and never reports a click.
struct SymbolButton final {
  /// The ImGui id; a "##" label keeps it out of sight.
  const char *id = "";
  Symbol symbol = Symbol::Entity;
  /// Shown on hover; may be null.
  const char *tooltip = nullptr;
  bool on = false;
  bool enabled = true;
  bool primary = false;
};

/// Draws `button` as a square the height of a frame at the cursor and
/// returns whether it was clicked this frame. Main thread, inside a
/// window.
bool symbol_button(const SymbolButton &button) noexcept;

/// Pushes the title face (Inter SemiBold) at `scale` times the body size,
/// or only the size when the title face did not load. Pair with
/// pop_title_font. Main thread, inside a frame.
void push_title_font(float scale = 1.0F) noexcept;

/// Pops what push_title_font pushed.
void pop_title_font() noexcept;

/// Draws the engine's icon (engine/core/app_icon.h) `size` pixels square
/// with its corner at `at`, both taken to whole pixels, in its own colours
/// whatever the theme and accent, as the taskbar shows it. Main thread,
/// inside a frame.
void draw_app_icon(ImDrawList *list, ImVec2 at, float size) noexcept;

/// A button in the accent, for the one action a screen leads with (New
/// Project, Create): the accent's base fill and its on-colour text, `size`
/// as ImGui::Button takes it. Returns whether it was clicked. Main thread,
/// inside a window.
bool primary_button(const char *label,
                    ImVec2 size = ImVec2(0.0F, 0.0F)) noexcept;

/// Starts a capsule: the items until end_capsule are drawn on a raised,
/// hairline-edged rounded rectangle that grows to fit them. Capsules do
/// not nest, and nothing inside may split the window's draw channels.
/// Main thread, inside a window.
void begin_capsule() noexcept;

/// Ends the capsule begin_capsule started and draws its backing.
void end_capsule() noexcept;

/// A thin vertical rule between groups on a toolbar row, the height of
/// the frame.
void toolbar_rule() noexcept;

/// The width toolbar_rule takes on its row, for a row that measures itself
/// before it is drawn.
float toolbar_rule_width() noexcept;

/// One text segment of a segmented control: `label` on a frame-high row
/// that fills with the soft accent and reads in the accent's text colour
/// while `*on`, then `count`, when given, in the tertiary text colour, as
/// a filter shows how many it holds. A click flips `*on` and returns true.
/// The label alone is the id, so a changing count never changes it, and a
/// "##" suffix may tell two apart. Where there is no room for words,
/// `symbol` is drawn in the label's place and hovering shows the label.
/// Main thread, inside a window; usually between begin_capsule and
/// end_capsule.
bool segment_toggle(const char *label, bool *on, const char *count = nullptr,
                    Symbol symbol = Symbol::Count) noexcept;

/// The width segment_toggle takes for `label`, `count` and `symbol` at the
/// current font.
float segment_width(const char *label, const char *count = nullptr,
                    Symbol symbol = Symbol::Count) noexcept;

/// A search field: the Search symbol, then `hint` until something is
/// typed, at `width`. What is typed is cleared by the button that then
/// stands at its end and by Escape. `tooltip`, what else may be typed, shows
/// on hover until the field is typed in; null for none. Returns whether the
/// text changed this frame. Main thread, inside a window.
bool search_field(const char *id, const char *hint, char *text,
                  std::size_t capacity, float width,
                  const char *tooltip = nullptr) noexcept;

/// Starts a list whose rows draw a pill under the selected and the hovered
/// one, as the Entities and Assets panels do: ImGui's own row fill is
/// cleared and the window's draw list split, so a pill lands under its
/// row's text. Nothing before end_rows may split the list again (no
/// capsule). Main thread, inside a window.
void begin_rows() noexcept;

/// Draws the pill under the row just drawn, the last item, across the
/// window's width and inset from its edges: the accent under a selected
/// row, the hover tone under a hovered one, nothing otherwise.
void row_pill(bool selected) noexcept;

/// The colour a row's text and symbol take: the accent's on-colour on a
/// selected row, `rest` otherwise.
ImU32 row_ink(bool selected, ThemeColor rest) noexcept;

/// Draws the chevron of a row that opens and closes, pointing down while it
/// is `open`, in `ink`: where ImGui draws the arrow of a tree node that
/// starts at `at` on the screen and is `height` tall, so that the node's own
/// press on its arrow is a press on the chevron. It adds no item. Main
/// thread, inside a window.
void draw_row_chevron(ImVec2 at, float height, bool open, ImU32 ink) noexcept;

/// Ends the list begin_rows started.
void end_rows() noexcept;

/// One row of a navigation list between begin_rows and end_rows, as the
/// Preferences window's pages and the project hub's sidebar are listed:
/// `symbol` then `label`, a frame high, with `trailing` (a count; nullptr
/// for none) quiet at its right end. The shown page's row is filled with
/// the soft accent, as a segment that is on is: the solid accent stays for
/// what is selected to act on and for a page's main button. `label` is the
/// row's id under "###page_". True on the click that chooses it. Main
/// thread, inside a window.
bool nav_row(Symbol symbol, const char *label, bool selected,
             const char *trailing) noexcept;

/// How many spaces a label opens with so its text starts at least `width`
/// pixels in, at the current font: a row's symbol is drawn in that room
/// while the label, its hit area and its keyboard navigation stay ImGui's.
/// Measured over a run of spaces, since one space's width is rounded up.
/// At most 64. Main thread, inside a frame.
int label_pad_spaces(float width) noexcept;

/// A button across the row with a dashed outline and the Plus symbol, the
/// way to add another item to what is above it; true on the frame it is
/// clicked. Main thread, inside a window.
bool dashed_button(const char *label) noexcept;

/// Draws `text` up to `end` (null for its end, past any "##" in it) from
/// `at` on the screen in `color`, cut with "..." at `right`, and returns
/// where what is drawn ends. It adds no item, and ImGui's text log gets the
/// text whole. Main thread, inside a window.
float draw_cut_text(const char *text, const char *end, ImVec2 at, float right,
                    const ImVec4 &color) noexcept;

/// A quiet, wrapped sentence that explains the controls beside it, or in
/// another `tone` reports on them. Main thread, inside a window.
void quiet_note(const char *text,
                ThemeTone tone = ThemeTone::Tertiary) noexcept;

/// One chip of a flow of names (tags, labels): `text` on a pill, after the
/// item before it where the row has room for it and on a new line where it
/// has not; `first` starts the flow. One that is `removable` ends in a
/// cross, and all of it is the button that removes it: true on its click.
/// Main thread, inside a window.
bool chip(const char *text, bool first, bool removable) noexcept;

/// What a panel says while it has nothing to show: `symbol` over `title`
/// and, quieter, `hint`, how to fill it (nullptr for none), centred and
/// wrapped to the panel. Main thread, inside a window.
void empty_state(Symbol symbol, const char *title, const char *hint) noexcept;

/// A section header in Facet's form: a chevron, the section's symbol and
/// its label on a full-width row that fills only on hover, with more room
/// above it than below. Clicking it opens or closes the section; the state
/// is kept in the window's storage under the label's id, `defaultOpen`
/// until first toggled. Returns whether the section is open. The header is
/// the last item, overlap allowed, so a caller may draw a button over its
/// right end (draw_component_header_menu); a label that would reach that
/// far is cut. Main thread, inside a window.
bool section_header(const char *label, Symbol symbol,
                    bool defaultOpen = true) noexcept;

} // namespace engine::editor
