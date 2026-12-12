// Declares the Particle System editor's document and logic: the open
// .particles asset as a document of its own (its undo history, dirty
// state, unsaved-change gate and disk check, through
// editor_asset_document.h), its edit buffer, the gesture bracketing that
// makes one drag one undo step, and the preview that simulates the buffer
// as it is edited. Drawing lives in editor_panels_particle.cpp; this
// module has no ImGui dependency, so its logic is testable headless.

#pragma once

#include <cstddef>
#include <cstdint>

#include "editor_asset_document.h"
#include "engine/editor/command_history.h"
#include "engine/runtime/particle_simulation.h"
#include "engine/runtime/particle_system.h"

namespace engine::editor {

/// The preview the panel draws: the buffer simulated at the origin in
/// fixed steps, started over whenever the buffer changes.
struct ParticlePreview final {
  /// Sized once, for the most particles an asset can keep, so an edit
  /// never reallocates it.
  runtime::ParticlePool pool{};
  /// Seconds owed to the fixed steps.
  float carry = 0.0F;
  bool playing = true;
  /// The buffer changed since the pool last started.
  bool restartPending = true;
  /// Half the height the preview shows, in metres, eased toward what the
  /// particles span so the view neither jumps nor clips them.
  float viewExtent = 1.0F;
};

/// The Particle System editor's state. Not copyable: it owns its history
/// and preview pool in place.
struct ParticleEditorState final : AssetDocument {
  ParticleEditorState() noexcept = default;
  ParticleEditorState(const ParticleEditorState &) = delete;
  ParticleEditorState &operator=(const ParticleEditorState &) = delete;

  runtime::ParticleSystemDesc buffer{};
  /// The buffer when the gesture under way began.
  runtime::ParticleSystemDesc gestureBefore{};
  /// This document's own history: its edits never enter the scene's.
  CommandHistory history{};
  ParticlePreview preview{};
};

/// One undoable edit of the open asset: execute and undo set the buffer to
/// the after or before value and restart the preview. The state must
/// outlive the command, which its own history holds.
struct ParticleEditCommand final : EditorCommand {
  ParticleEditorState *state = nullptr;
  runtime::ParticleSystemDesc before{};
  runtime::ParticleSystemDesc after{};

  bool execute() noexcept override;
  bool undo() noexcept override;
  std::size_t memory_bytes() const noexcept override { return sizeof(*this); }
};

/// The editor's steps for `state`, as the document gate calls them.
AssetDocumentOps particle_editor_ops(ParticleEditorState &state) noexcept;

/// `state` as the editor-wide gates and the shared panel parts see it.
AssetDocumentRef particle_editor_document(ParticleEditorState &state) noexcept;

/// True when the buffer differs from its file (asset_document_is_dirty).
bool particle_editor_is_dirty(const ParticleEditorState &state) noexcept;

/// Opens `virtualPath`, a .particles asset, through the gate: kept as is
/// when already open, deferred behind the prompt while the open one is
/// dirty. An asset that will not load opens with `found` false.
void open_particle_editor(ParticleEditorState &state,
                          const char *virtualPath) noexcept;
/// Closes at once when clean, otherwise arms the prompt.
void request_close_particle_editor(ParticleEditorState &state) noexcept;
/// Closes without asking, dropping the history.
void close_particle_editor(ParticleEditorState &state) noexcept;

/// The prompt's Save, Discard and Cancel (asset_document_prompt_*).
void particle_editor_prompt_choose_save(ParticleEditorState &state) noexcept;
void particle_editor_prompt_choose_discard(
    ParticleEditorState &state) noexcept;
void particle_editor_prompt_choose_cancel(ParticleEditorState &state) noexcept;

/// Writes the buffer to its file through a staged sibling and an atomic
/// replace, unless the file changed on disk since it was read (then
/// diskConflict, unless `overwrite`). False, the file untouched and
/// lastSaveError set, on refusal, an invalid buffer or a failed write.
bool save_particle_editor(ParticleEditorState &state, bool overwrite) noexcept;
/// Re-reads the file over the buffer; false, changing nothing, when it
/// will not load.
bool reload_particle_editor_from_disk(ParticleEditorState &state) noexcept;

/// Records the panel's frame: `beforeFrame` is the buffer before any widget
/// ran, `changed` whether one changed it, `anyItemActive` whether one is
/// still held. The first changed frame opens a gesture; the frame nothing
/// is held closes it as one ParticleEditCommand, when the buffer differs
/// from where the gesture began. A change restarts the preview.
void particle_editor_apply_frame(ParticleEditorState &state,
                                 const runtime::ParticleSystemDesc &beforeFrame,
                                 bool changed, bool anyItemActive) noexcept;

/// Advances the preview by `seconds` of wall time in fixed steps, at most
/// a quarter second's worth, starting it over first when the buffer
/// changed. Nothing while paused or no valid asset is open. Allocates only
/// the first time it starts.
void particle_editor_advance_preview(ParticleEditorState &state,
                                     float seconds) noexcept;

/// Drops everything without recording a gesture or asking: the session is
/// ending or its World is being replaced.
void reset_particle_editor(ParticleEditorState &state) noexcept;

} // namespace engine::editor
