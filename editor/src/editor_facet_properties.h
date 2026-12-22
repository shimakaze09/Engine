// Facet's settings rows: a label and its value in two columns, the switch a
// yes-or-no value uses, the card that sets a group of rows off, and how a
// name in code reads as a label. The Inspector, the asset details, the
// settings windows and the asset editors are all built from them.

#pragma once

#include <cstddef>
#include <cstdint>

namespace engine::editor {

/// The id a property row's value widget takes inside begin_property's
/// scope; every row has its own scope, so the ids never collide.
inline constexpr const char *kPropertyValueId = "##value";

/// Starts a property row in the Inspector's two columns. A `label` that
/// shows text is drawn at the left in the secondary text colour, and the
/// cursor is left at the value column with the next item's width filling
/// the row; a "##" label draws nothing and leaves the next item's width as
/// it was. The label column is two fifths of the row, widened to the
/// widest label up to half the row the window drew last frame, so every
/// row's value lines up and no label is cut short. The value reaches into
/// the label's column where its own is narrower than it needs: than
/// `minValueWidth` pixels, or than a word takes, whichever is more. Where
/// the label then does not fit, or is wider than half the row, the value
/// stands on the line under it, indented, filling the row, as Unity's
/// Inspector stacks a vector field in a narrow panel; only a label wider
/// than the whole row is cut with "..." and shown whole on hover. Either
/// way `label` becomes the id scope, which end_property closes. Main
/// thread, inside a window.
void begin_property(const char *label, float minValueWidth = 0.0F) noexcept;

/// Starts a row with no label, whose content stands in the value column:
/// what belongs to the value above it, such as a line that explains it or
/// the buttons that act on it. `id` becomes the id scope, which
/// end_property closes. Main thread, inside a window.
void begin_value_row(const char *id) noexcept;

/// Ends the row begin_property or begin_value_row started.
void end_property() noexcept;

/// A row that holds one button, sized to its text, in the value column
/// under the value it acts on; where the column is too narrow for it, it
/// reaches into the label's. True on its click. show_item_tooltip right
/// after it is the button's. Main thread, inside a window.
bool value_button(const char *label) noexcept;

/// The widest a choice's drop-down is on a page with room to spare.
inline constexpr float kChoiceWidth = 240.0F;

/// Sets how wide the next item, a property row's value, is drawn: as wide
/// as its room in a panel, where the fields then end on one line too, and
/// at most `most` unscaled pixels in a row wider than a panel's, where a
/// field is sized to what it holds. Main thread, after begin_property.
void cap_value_width(float most) noexcept;

/// A whole property row whose value is `text` to read, not to edit, in line
/// with the text inside the fields around it. It is cut with "..." where it
/// does not fit; hovering it shows `whole`, or without one the cut text.
/// Main thread, inside a window.
void text_row(const char *label, const char *text,
              const char *whole = nullptr) noexcept;

/// A property row for a value that is only kept, such as one whose property
/// is gone: `name`, the value as `text` to read, as text_row draws it, and
/// at the row's end a button that removes it, which `tooltip` names. True on
/// its click. Main thread, inside a window.
bool kept_row(const char *name, const char *text, const char *tooltip) noexcept;

/// Shows `text`, what a setting is for, and under it `why`, the reason it
/// cannot be changed now, while the pointer rests on the label or the
/// value of the property row drawn last in this window, below what the
/// value's own tooltip says; null or empty shows nothing. Main thread,
/// right after the row.
void explain_row(const char *text, const char *why = nullptr) noexcept;

/// The menu `id` of the property row drawn last, which a right-click on its
/// label opens as one on its value does; true while it is open: fill it and
/// close it with ImGui::EndPopup. Main thread, right after the row.
bool begin_row_menu(const char *id) noexcept;

/// Heads a group of a card's rows, or of a list's: `label`, nearer to what
/// it heads than to what stands above it. Main thread, inside a window.
void group_heading(const char *label) noexcept;

/// Heads the rows of one item of a list on a card (a burst, a key):
/// `label`, then at the row's end a button that removes the item, which
/// `tooltip` names. The button stands beside the item it removes, as a
/// component's does in its header. True on its click. Main thread, inside
/// a window.
bool item_heading(const char *label, const char *tooltip) noexcept;

/// How far apart a card sets its rows.
enum class CardRows : std::uint8_t {
  Close, ///< A panel's, where many rows are read together.
  Apart, ///< A settings page's, which has the room.
};

/// Starts a card: the rows drawn until end_card sit on one raised, rounded
/// surface, inset from its edges, which alone groups them: rows are told
/// apart by the room between them and no line is drawn. A card inside a
/// card is drawn as part of the outer one, whose `rows` it keeps. Main
/// thread, inside a window.
void begin_card(CardRows rows = CardRows::Close) noexcept;

/// Ends the card begin_card started and draws its surface behind it.
void end_card() noexcept;

/// A switch for a yes-or-no value at the end of the row: a pill that
/// fills with the accent and moves its knob over when on. Clicking it flips
/// `*on` and returns true that frame. Main thread, inside a window.
bool toggle_switch(const char *id, bool *on) noexcept;

/// A whole property row holding a switch: `label`, then the switch at the
/// row's end, or on a page wider than a panel, where that is far from the
/// label, at the start of the value column; under the ids begin_property
/// and kPropertyValueId give a row. A switch needs little room, so its
/// label has the rest of the row, however long, and is cut only past that.
/// Returns true on the frame that flips `*on`. Main thread, inside a
/// window.
bool switch_row(const char *label, bool *on) noexcept;

/// Writes `name`, a field or property name as code spells it, as a label
/// reads: words split at an underscore and before a capital that starts
/// one ("halfExtents", "cast_shadows" and "HDRColor" become "Half
/// Extents", "Cast Shadows" and "HDR Color"), the first letter capital,
/// as Unity's Inspector shows a field. Cut to `capacity`; `out` is
/// always terminated.
void nice_label(const char *name, char *out, std::size_t capacity) noexcept;

} // namespace engine::editor
