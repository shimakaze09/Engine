// Declares the editor's main menus, its document prompts and the entity
// hierarchy panel.
// Split out of editor.cpp (REVIEW_FINDINGS A3).

#pragma once

#include "engine/core/engine_stats.h"

namespace engine::editor {

/// Draws the File, Edit, Entity, Window and Help menus into the menu bar
/// being built (editor_chrome.h's top bar), with the About popup.
void draw_main_menus() noexcept;
/// Draws the document prompts the menus and shortcuts open: unsaved
/// changes, a scene changed on disk, and crash recovery. Once per frame,
/// after the top bar.
void draw_document_prompts() noexcept;
/// Draws the entity hierarchy panel.
void draw_entities_panel() noexcept;

/// Places the next button beside the last item when it fits within the
/// window's content width, and otherwise leaves it to start the next line,
/// so a row of buttons wraps in a narrow panel instead of clipping.
void same_line_if_button_fits(const char *nextButtonLabel) noexcept;

} // namespace engine::editor
