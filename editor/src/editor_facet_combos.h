// Facet's drop-down fields: the field with its chevron, and the rows of the
// list it opens, which are a menu's, the choice in use checked. ImGui keeps
// the behaviour (opening, keyboard, closing on a choice).

#pragma once

#include "editor_symbols.h"

#include "imgui.h"

namespace engine::editor {

/// Starts a menu field as ImGui::BeginCombo does, drawn in Facet's way:
/// `preview` cut with "..." to the frame, whole in a tooltip then, and a
/// chevron at its end, in place of ImGui's arrow block. A nullptr `preview`
/// leaves the frame's face to the caller, which keeps combo_chevron_room()
/// clear at its right. True while its list is open; fill it with
/// choice_item and close it with ImGui::EndCombo. Main thread, inside a
/// window.
bool begin_combo(const char *id, const char *preview,
                 ImGuiComboFlags flags = ImGuiComboFlags_None) noexcept;

/// The width at a combo frame's right end its chevron takes, at the
/// current font. Main thread, inside a frame.
float combo_chevron_room() noexcept;

/// A row of a drop-down list, checked while it is the choice in use, which
/// a list opens scrolled to; `symbol` before `label`, or none for
/// Symbol::Count. True on the click that chooses it, which closes the list.
/// Main thread, between begin_combo and ImGui::EndCombo.
bool choice_item(Symbol symbol, const char *label, bool chosen) noexcept;
/// A choice without a symbol.
bool choice_item(const char *label, bool chosen) noexcept;

/// A menu field over the `count` choices in `names`, `*index` the chosen
/// one, as ImGui::Combo is, drawn as begin_combo; true when a choice
/// changed `*index`. Main thread, inside a window.
bool combo(const char *id, int *index, const char *const *names,
           int count) noexcept;

} // namespace engine::editor
