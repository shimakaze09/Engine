// Declares the questions the editor asks before a document's work would be
// lost: unsaved changes, a scene another program changed on disk, and the
// copy a session that did not end cleanly left behind. They only present the
// choice; what each answer does is the document's own code
// (editor_scene_document.h, editor_autosave.h).

#pragma once

namespace engine::editor {

/// Draws whichever of the questions is open. Once per frame, after the top
/// bar, inside an ImGui frame. Main thread.
void draw_document_prompts() noexcept;

} // namespace engine::editor
