// Facet's shared controls: the symbol button every toolbar is built from,
// the raised capsule that groups a few of them, the section header every
// collapsible section uses, the card a section's rows sit in, the switch a
// yes-or-no row uses and the dashed button that adds to a list, drawn from
// the theme's tokens so the window chrome, the Scene view and the panels
// look alike.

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

/// One text segment of a segmented control: `label` on a frame-high row
/// that fills with the soft accent and reads in the accent's text colour
/// while `*on`, then `count`, when given, in the tertiary text colour, as
/// a filter shows how many it holds. A click flips `*on` and returns true.
/// The label alone is the id, so a changing count never changes it, and a
/// "##" suffix may tell two apart. Main thread, inside a window; usually
/// between begin_capsule and end_capsule.
bool segment_toggle(const char *label, bool *on,
                    const char *count = nullptr) noexcept;

/// The width segment_toggle takes for `label` and `count` at the current
/// font.
float segment_width(const char *label, const char *count = nullptr) noexcept;

/// A search field: the Search symbol, then `hint` until something is
/// typed, at `width`. What is typed is cleared by the button that then
/// stands at its end and by Escape. Returns whether the text changed this
/// frame. Main thread, inside a window.
bool search_field(const char *id, const char *hint, char *text,
                  std::size_t capacity, float width) noexcept;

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

/// The id a property row's value widget takes inside begin_property's
/// scope; every row has its own scope, so the ids never collide.
inline constexpr const char *kPropertyValueId = "##value";

/// Starts a property row in the Inspector's two columns. A `label` that
/// shows text is drawn at the left in the secondary text colour, and the
/// cursor is left at the value column with the next item's width filling
/// the row; a "##" label draws nothing and leaves the next item's width as
/// it was. The label column is two fifths of the row, widened to the
/// widest label up to half the row the window drew last frame, so every
/// row's value lines up and no label is cut short. A label wider than
/// that, or a value that needs more than `minValueWidth` pixels the value
/// column cannot give, puts the value on the line under its label,
/// indented, filling the row, as Unity's Inspector stacks a vector field
/// in a narrow panel; only a label wider than the whole row is cut with
/// "..." and shown whole on hover. Either way `label` becomes the id
/// scope, which end_property closes. Main thread, inside a window.
void begin_property(const char *label, float minValueWidth = 0.0F) noexcept;

/// Ends the row begin_property started.
void end_property() noexcept;

/// How far apart a card sets its rows.
enum class CardRows : std::uint8_t {
  Close, ///< A panel's, where many rows are read together.
  Apart, ///< A settings page's, which has the room.
};

/// Starts a card: the rows drawn until end_card sit on one raised, rounded
/// surface, inset from its edges, with a hairline between successive
/// property rows, as Apple's grouped lists set settings out. A card inside
/// a card is drawn as part of the outer one, whose `rows` it keeps. Main
/// thread, inside a window.
void begin_card(CardRows rows = CardRows::Close) noexcept;

/// Ends the card begin_card started and draws its surface behind it.
void end_card() noexcept;

/// A switch for a yes-or-no value at the end of the row: a pill that
/// fills with the accent and moves its knob over when on. Clicking it, or
/// Space or Enter while it has keyboard focus, flips `*on` and returns
/// true that frame. Main thread, inside a window.
bool toggle_switch(const char *id, bool *on) noexcept;

/// A button across the row with a dashed outline and the Plus symbol, the
/// way to add another item to what is above it; true on the frame it is
/// clicked. Main thread, inside a window.
bool dashed_button(const char *label) noexcept;

/// Starts a menu field as ImGui::BeginCombo does, drawn in Facet's way:
/// `preview` cut with "..." to the frame and a chevron at its end, in
/// place of ImGui's arrow block. A nullptr `preview` leaves the frame's
/// face to the caller, which keeps combo_chevron_room() clear at its
/// right. True while its menu is open; close that with ImGui::EndCombo.
/// Main thread, inside a window.
bool begin_combo(const char *id, const char *preview,
                 ImGuiComboFlags flags = ImGuiComboFlags_None) noexcept;

/// The width at a combo frame's right end its chevron takes, at the
/// current font. Main thread, inside a frame.
float combo_chevron_room() noexcept;

/// A menu row in Facet's form: `symbol` in the menu's symbol column before
/// `label`, then `shortcut` (nullptr for none) at the row's end and a check
/// while `checked`, as the mockup's menus read; otherwise ImGui::MenuItem,
/// whose id `label` keeps. Rows without a symbol in the same menu keep the
/// column's room, so labels line up. True on the click that chooses it.
/// Main thread, inside a menu or popup.
bool menu_item(Symbol symbol, const char *label, const char *shortcut = nullptr,
               bool checked = false, bool enabled = true) noexcept;

/// A submenu row with `symbol` in the menu's symbol column, as
/// ImGui::BeginMenu: true while the submenu is open; close it with
/// ImGui::EndMenu. Main thread, inside a menu or popup.
bool begin_menu(Symbol symbol, const char *label, bool enabled = true) noexcept;

/// A menu field over the `count` choices in `names`, `*index` the chosen
/// one, as ImGui::Combo is, drawn as begin_combo; true when a choice
/// changed `*index`. Main thread, inside a window.
bool combo(const char *id, int *index, const char *const *names,
           int count) noexcept;

/// Writes `name`, a field or property name as code spells it, as a label
/// reads: words split at an underscore and before a capital that starts
/// one ("halfExtents", "cast_shadows" and "HDRColor" become "Half
/// Extents", "Cast Shadows" and "HDR Color"), the first letter capital,
/// as Unity's Inspector shows a field. Cut to `capacity`; `out` is
/// always terminated.
void nice_label(const char *name, char *out, std::size_t capacity) noexcept;

/// A section header in Facet's form: a chevron, the section's symbol and
/// its label on a full-width row that fills only on hover, with a hairline
/// above it. Clicking it opens or closes the section; the state is kept in
/// the window's storage under the label's id, `defaultOpen` until first
/// toggled. Returns whether the section is open. The header is the last
/// item, overlap allowed, so a caller may draw a button over its right end
/// (draw_component_header_menu). Main thread, inside a window.
bool section_header(const char *label, Symbol symbol,
                    bool defaultOpen = true) noexcept;

} // namespace engine::editor
