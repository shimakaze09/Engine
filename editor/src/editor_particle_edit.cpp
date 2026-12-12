// Implements the Particle System editor's document, undoable edit command,
// gesture bracketing and preview declared in editor_particle_edit.h.

#include "editor_particle_edit.h"

#include <cstdio>
#include <new>

#include "engine/core/logging.h"

namespace engine::editor {

namespace {

constexpr const char *kLogChannel = "editor.particles";
/// The preview steps as play does, at the engine's fixed rate.
constexpr float kPreviewStep = 1.0F / 60.0F;
/// Wall time the preview catches up at most, so a long stall (a dialog,
/// the window dragged) costs a few steps rather than a second's worth.
constexpr float kMaxPreviewCatchUp = 0.25F;
constexpr std::uint64_t kPreviewSeed = 1U;

ParticleEditorState &state_of(void *context) noexcept {
  return *static_cast<ParticleEditorState *>(context);
}

/// Records the gesture under way, if any, as one command, when the buffer
/// moved from where it began.
void finalize_gesture(ParticleEditorState &state) noexcept {
  if (!state.gestureActive) {
    return;
  }
  state.gestureActive = false;
  if (runtime::particle_systems_equal(state.gestureBefore, state.buffer)) {
    return;
  }
  auto *command = new (std::nothrow) ParticleEditCommand();
  if (command == nullptr) {
    // The buffer already holds the gesture; without a command the history
    // cannot account for it, so the document stays dirty by hand.
    state.unrecordedEdit = true;
    char message[400] = {};
    std::snprintf(message, sizeof(message),
                  "edit to %s could not be recorded for undo (out of "
                  "memory); it stays unsaved until saved or reloaded",
                  state.virtualPath);
    core::log_message(core::LogLevel::Error, kLogChannel, message);
    return;
  }
  command->state = &state;
  command->before = state.gestureBefore;
  command->after = state.buffer;
  state.history.execute(command);
}

bool write_buffer(void *context) noexcept {
  ParticleEditorState &state = state_of(context);
  if (!runtime::particle_system_is_valid(state.buffer)) {
    std::snprintf(state.lastSaveError, sizeof(state.lastSaveError),
                  "%.200s has a value out of range; it was not written",
                  state.virtualPath);
    return false;
  }
  if (!runtime::save_particle_system(state.virtualPath, state.buffer)) {
    std::snprintf(state.lastSaveError, sizeof(state.lastSaveError),
                  "failed to write Particle System %.200s", state.virtualPath);
    return false;
  }
  return true;
}

bool reload_buffer(void *context) noexcept {
  ParticleEditorState &state = state_of(context);
  runtime::ParticleSystemDesc loaded{};
  if (!runtime::load_particle_system(state.virtualPath, &loaded)) {
    return false;
  }
  state.buffer = loaded;
  state.preview.restartPending = true;
  asset_document_mark_saved(state, state.history);
  return true;
}

/// Loads `virtualPath` as a fresh document; the open one is clean or
/// discarded by now, so none of its commands can still matter.
void open_document(void *context, const char *virtualPath) noexcept {
  ParticleEditorState &state = state_of(context);
  finalize_gesture(state);
  const bool wasUndoTarget = state.undoTarget;
  asset_document_clear(state);
  state.history.clear();
  const runtime::ParticleSystemDesc defaults{};
  state.buffer = defaults;
  state.preview.restartPending = true;
  state.preview.carry = 0.0F;
  state.open = true;
  state.undoTarget = wasUndoTarget;
  std::snprintf(state.virtualPath, sizeof(state.virtualPath), "%s",
                virtualPath);
  runtime::ParticleSystemDesc loaded{};
  state.found = runtime::load_particle_system(virtualPath, &loaded);
  if (state.found) {
    state.buffer = loaded;
    asset_document_mark_saved(state, state.history);
  }
}

void close_document(void *context) noexcept {
  close_particle_editor(state_of(context));
}

} // namespace

bool ParticleEditCommand::execute() noexcept {
  state->buffer = after;
  state->preview.restartPending = true;
  return true;
}

bool ParticleEditCommand::undo() noexcept {
  state->buffer = before;
  state->preview.restartPending = true;
  return true;
}

AssetDocumentOps particle_editor_ops(ParticleEditorState &state) noexcept {
  AssetDocumentOps ops{};
  ops.context = &state;
  ops.logChannel = kLogChannel;
  ops.finalize_gesture = [](void *context) noexcept {
    finalize_gesture(state_of(context));
  };
  ops.open = &open_document;
  ops.close = &close_document;
  ops.write = &write_buffer;
  ops.reload = &reload_buffer;
  return ops;
}

AssetDocumentRef particle_editor_document(ParticleEditorState &state) noexcept {
  AssetDocumentRef ref{};
  ref.kind = "Particle System";
  ref.document = &state;
  ref.history = &state.history;
  ref.ops = particle_editor_ops(state);
  return ref;
}

bool particle_editor_is_dirty(const ParticleEditorState &state) noexcept {
  return asset_document_is_dirty(state, state.history);
}

void open_particle_editor(ParticleEditorState &state,
                          const char *virtualPath) noexcept {
  asset_document_request_open(state, state.history, particle_editor_ops(state),
                              virtualPath);
}

void request_close_particle_editor(ParticleEditorState &state) noexcept {
  asset_document_request_close(state, state.history,
                               particle_editor_ops(state));
}

void close_particle_editor(ParticleEditorState &state) noexcept {
  asset_document_close(state, state.history, particle_editor_ops(state));
}

void particle_editor_prompt_choose_save(ParticleEditorState &state) noexcept {
  asset_document_prompt_save(state, state.history, particle_editor_ops(state));
}

void particle_editor_prompt_choose_discard(
    ParticleEditorState &state) noexcept {
  asset_document_prompt_discard(state, particle_editor_ops(state));
}

void particle_editor_prompt_choose_cancel(ParticleEditorState &state) noexcept {
  asset_document_prompt_cancel(state);
}

bool save_particle_editor(ParticleEditorState &state, bool overwrite) noexcept {
  return asset_document_save(state, state.history, particle_editor_ops(state),
                             overwrite);
}

bool reload_particle_editor_from_disk(ParticleEditorState &state) noexcept {
  return asset_document_reload(state, particle_editor_ops(state));
}

void particle_editor_apply_frame(ParticleEditorState &state,
                                 const runtime::ParticleSystemDesc &beforeFrame,
                                 bool changed, bool anyItemActive) noexcept {
  if (!state.open || !state.found) {
    return;
  }
  if (changed) {
    if (!state.gestureActive) {
      state.gestureActive = true;
      state.gestureBefore = beforeFrame;
    }
    state.preview.restartPending = true;
  }
  if (state.gestureActive && !anyItemActive) {
    finalize_gesture(state);
  }
}

void particle_editor_advance_preview(ParticleEditorState &state,
                                     float seconds) noexcept {
  ParticlePreview &preview = state.preview;
  if (!state.open || !state.found || !preview.playing ||
      !runtime::particle_system_is_valid(state.buffer)) {
    return;
  }
  if ((preview.pool.capacity() == 0U) &&
      !preview.pool.reset(runtime::kMaxParticlesPerEmitter, kPreviewSeed)) {
    return;
  }
  if (preview.restartPending) {
    preview.restartPending = false;
    preview.pool.clear();
    preview.pool.play();
    preview.carry = 0.0F;
  }
  preview.carry += (seconds > 0.0F) ? seconds : 0.0F;
  preview.carry =
      (preview.carry < kMaxPreviewCatchUp) ? preview.carry : kMaxPreviewCatchUp;
  const runtime::ParticleEmitterPlacement placement{};
  while (preview.carry >= kPreviewStep) {
    preview.pool.step(state.buffer, placement, kPreviewStep);
    preview.carry -= kPreviewStep;
  }
}

void reset_particle_editor(ParticleEditorState &state) noexcept {
  asset_document_clear(state);
  state.history.clear();
  const runtime::ParticleSystemDesc defaults{};
  state.buffer = defaults;
  state.gestureBefore = defaults;
  state.preview.pool.release();
  state.preview.carry = 0.0F;
  state.preview.playing = true;
  state.preview.restartPending = true;
}

} // namespace engine::editor
