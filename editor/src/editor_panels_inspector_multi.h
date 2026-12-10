// The Inspector's body for a multi-entity selection: which components get
// a per-field section and which are deferred to their single-entity
// drawers, and the drawing of those sections over the selection.

#pragma once

#include "editor_component_registry.h"

namespace engine::editor {

/// True when `type` has a reflected per-field section in the multi-object
/// Inspector inventory.
bool multi_edit_section_listed(ComponentEditType type) noexcept;

/// True when `type` is explicitly deferred from per-field multi-edit (the
/// custom-drawer components tracked). Every registry edit
/// type is exactly one of listed or deferred, enforced at compile time.
bool multi_edit_type_deferred(ComponentEditType type) noexcept;

/// Draws the Inspector's multi-selection body: the selection count, a
/// Delete Selected button (the Delete action, one undoable command), and
/// one section per component common to every selected entity, each
/// reflected field shown with a "(mixed)" suffix when the selection
/// disagrees on its value. No-ops when the selection has fewer than two
/// entities (the single-entity Inspector handles that case). Draw code
/// only: the functions above it and the Delete action carry the tested
/// contract.
void draw_multi_select_inspector_panel() noexcept;

} // namespace engine::editor
