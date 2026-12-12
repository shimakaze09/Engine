// Implements the Particle System editor's document entry points, over the
// shared value document (editor_value_document.h), and its preview,
// declared in editor_particle_edit.h.

#include "editor_particle_edit.h"

namespace engine::editor {

namespace {

/// The preview steps as play does, at the engine's fixed rate.
constexpr float kPreviewStep = 1.0F / 60.0F;
/// Wall time the preview catches up at most, so a long stall (a dialog,
/// the window dragged) costs a few steps rather than a second's worth.
constexpr float kMaxPreviewCatchUp = 0.25F;
constexpr std::uint64_t kPreviewSeed = 1U;

} // namespace

AssetDocumentRef particle_editor_document(ParticleEditorState &state) noexcept {
  return value_document_ref(state);
}

bool particle_editor_is_dirty(const ParticleEditorState &state) noexcept {
  return value_document_is_dirty(state);
}

void open_particle_editor(ParticleEditorState &state,
                          const char *virtualPath) noexcept {
  open_value_document(state, virtualPath);
}

void request_close_particle_editor(ParticleEditorState &state) noexcept {
  request_close_value_document(state);
}

void close_particle_editor(ParticleEditorState &state) noexcept {
  close_value_document(state);
}

void particle_editor_prompt_choose_save(ParticleEditorState &state) noexcept {
  value_document_prompt_save(state);
}

void particle_editor_prompt_choose_discard(
    ParticleEditorState &state) noexcept {
  value_document_prompt_discard(state);
}

void particle_editor_prompt_choose_cancel(ParticleEditorState &state) noexcept {
  value_document_prompt_cancel(state);
}

bool save_particle_editor(ParticleEditorState &state, bool overwrite) noexcept {
  return save_value_document(state, overwrite);
}

bool reload_particle_editor_from_disk(ParticleEditorState &state) noexcept {
  return reload_value_document(state);
}

void particle_editor_apply_frame(ParticleEditorState &state,
                                 const runtime::ParticleSystemDesc &beforeFrame,
                                 bool changed, bool anyItemActive) noexcept {
  value_document_apply_frame(state, beforeFrame, changed, anyItemActive);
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
  reset_value_document(state);
  state.preview.pool.release();
  state.preview.carry = 0.0F;
  state.preview.playing = true;
  state.preview.restartPending = true;
}

} // namespace engine::editor
