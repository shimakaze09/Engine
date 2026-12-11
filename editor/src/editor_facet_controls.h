// Facet's shared controls: the symbol button every toolbar is built from
// and the raised capsule that groups a few of them, drawn from the theme's
// tokens so the window chrome, the Scene view and the panels look alike.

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

} // namespace engine::editor
