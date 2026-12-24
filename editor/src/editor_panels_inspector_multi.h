// The Inspector's body for a multi-entity selection: a section of fields for
// each component that every selected entity has.

#pragma once

namespace engine::editor {

/// Draws the Inspector's multi-selection body: the selection count, and one
/// section per component common to every selected entity, each reflected
/// field shown with a "(mixed)" suffix when the selection disagrees on its
/// value. No-ops when the selection has fewer than two entities (the
/// single-entity Inspector handles that case).
void draw_multi_select_inspector_panel() noexcept;

} // namespace engine::editor
