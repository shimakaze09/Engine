// Facet's shared controls: the symbol button every toolbar is built from,
// the raised capsule that groups a few of them, and the section header
// every collapsible section uses, drawn from the theme's tokens so the
// window chrome, the Scene view and the panels look alike.

#pragma once

#include "editor_symbols.h"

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
