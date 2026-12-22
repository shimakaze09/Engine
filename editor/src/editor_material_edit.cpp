// Implements the material editor's state, undoable edit command, document
// dirty tracking, unsaved-change gate, and business logic declared in
// editor_material_edit.h.

#include "editor_material_edit.h"

#include <cstdio>
#include <cstring>
#include <new>

#include "editor_session.h"
#include "engine/core/logging.h"
#include "engine/renderer/material_inheritance.h"
#include "engine/runtime/editor_asset_service.h"
#include "engine/runtime/editor_bridge.h"
#include "engine/runtime/scene_serializer.h"

namespace engine::editor {

namespace {

constexpr const char *kLogChannel = "editor.material";

MaterialEditorState g_state{};
// Beside g_state rather than inside it: CommandHistory is neither copyable
// nor movable, and the state is reset by whole-value assignment.
CommandHistory g_history{};

/// Finalizes any in-progress gesture on the currently-open material,
/// pushing an undo step only when the buffer actually differs from the
/// gesture's starting point. Safe to call when no gesture is active.
void finalize_pending_gesture() noexcept {
  if (!g_state.gestureActive) {
    return;
  }
  g_state.gestureActive = false;

  // Compared through the renderer's field table, so every authored field
  // (the shading model included) counts, and a field added later does too.
  if ((renderer::material_changed_fields(
           g_state.gestureBeforeParams, g_state.gestureBeforeSlots,
           g_state.buffer, g_state.textureSlots) == 0U) &&
      renderer::same_authored_parameters(g_state.gestureBeforeParameters,
                                         g_state.parameters)) {
    return;
  }

  auto *cmd = new (std::nothrow) MaterialEditCommand();
  if (cmd == nullptr) {
    // The live record already carries the gesture (apply_frame wrote it
    // every changed frame); without a command the history cannot account
    // for it, so the document tracks it as dirty by hand.
    g_state.unrecordedEdit = true;
    char message[400] = {};
    std::snprintf(message, sizeof(message),
                  "material edit to %s could not be recorded for undo "
                  "(out of memory); the document stays unsaved until "
                  "saved or reloaded",
                  g_state.virtualPath);
    core::log_message(core::LogLevel::Error, kLogChannel, message);
    return;
  }
  cmd->materialId = g_state.materialId;
  cmd->before = g_state.gestureBeforeParams;
  cmd->slotsBefore = g_state.gestureBeforeSlots;
  cmd->after = g_state.buffer;
  cmd->slotsAfter = g_state.textureSlots;
  cmd->overridesBefore = g_state.gestureBeforeOverrides;
  cmd->overridesAfter = runtime::editor_material_overrides(g_state.materialId);
  cmd->parametersBefore = g_state.gestureBeforeParameters;
  cmd->parametersAfter = g_state.parameters;
  g_history.execute(cmd);
}

/// Shows in the panel what a command just restored to `materialId`'s live
/// record, when that material is the open one. The panel's fields are what
/// the next edit writes back whole, so a field left stale would undo the
/// undo.
void show_restored_material(content::AssetId materialId) noexcept {
  if (!g_state.open || !g_state.found || (g_state.materialId != materialId)) {
    return;
  }
  const runtime::EditorMaterialState live =
      runtime::editor_load_material(g_state.virtualPath);
  if (live.found && (live.materialId == materialId)) {
    g_state.buffer = live.params;
    g_state.textureSlots = live.textureSlots;
    g_state.parameters = live.parameters;
    g_state.inheritedParameters = live.inheritedParameters;
  }
}

/// Writes the open material; the gate has checked its file first.
bool write_material(void *) noexcept {
  const char *parent = g_state.hasParent ? g_state.parentVirtualPath : nullptr;
  if (!runtime::editor_save_material(g_state.virtualPath, parent)) {
    std::snprintf(g_state.lastSaveError, sizeof(g_state.lastSaveError),
                  "failed to write material %s", g_state.virtualPath);
    return false;
  }
  return true;
}

/// Copies a loaded bridge state into the panel state.
void show_loaded_state(const runtime::EditorMaterialState &loaded) noexcept {
  g_state.materialId = loaded.materialId;
  g_state.buffer = loaded.params;
  g_state.textureSlots = loaded.textureSlots;
  g_state.parameters = loaded.parameters;
  g_state.inheritedParameters = loaded.inheritedParameters;
  g_state.hasParent = loaded.hasParent;
  std::snprintf(g_state.parentVirtualPath, sizeof(g_state.parentVirtualPath),
                "%s", loaded.parentVirtualPath);
}

/// Opens a gesture on the open material whose starting point is what
/// `params`, `slots` and `parameters` hold.
void begin_gesture(
    const renderer::Material &params,
    const renderer::MaterialTextureSlots &slots,
    const renderer::MaterialParameterValues &parameters) noexcept {
  g_state.gestureActive = true;
  g_state.gestureBeforeParams = params;
  g_state.gestureBeforeSlots = slots;
  g_state.gestureBeforeParameters = parameters;
  g_state.gestureBeforeOverrides =
      runtime::editor_material_overrides(g_state.materialId);
}

/// The gate's reload step: the file's material replaces the live record as
/// one undoable edit, so Undo brings back what it replaced. One that would
/// not open until now has no record to replace, nor anything to go back to.
bool reload_material(void *) noexcept {
  // Taken before the record is read again, which drops its overrides too.
  if (g_state.found) {
    begin_gesture(g_state.buffer, g_state.textureSlots, g_state.parameters);
  }
  const runtime::EditorMaterialState reloaded =
      g_state.found ? runtime::editor_reload_material(g_state.virtualPath)
                    : runtime::editor_load_material(g_state.virtualPath);
  if (!reloaded.found) {
    g_state.gestureActive = false;
    return false;
  }
  g_state.found = true;
  show_loaded_state(reloaded);
  finalize_pending_gesture();
  asset_document_mark_saved(g_state, g_history);
  return true;
}

/// Loads `virtualPath` into a fresh state (history dropped): the previous
/// material, if any, is clean by the time this runs, so no command of its
/// can still matter.
void perform_open_material(void *, const char *virtualPath) noexcept {
  finalize_pending_gesture();
  const bool wasUndoTarget = g_state.undoTarget;

  const runtime::EditorMaterialState loaded =
      runtime::editor_load_material(virtualPath);
  g_state = MaterialEditorState{};
  g_history.clear();
  g_state.open = true;
  g_state.found = loaded.found;
  g_state.undoTarget = wasUndoTarget;
  std::snprintf(g_state.virtualPath, sizeof(g_state.virtualPath), "%s",
                virtualPath);
  if (loaded.found) {
    show_loaded_state(loaded);
    asset_document_mark_saved(g_state, g_history);
  }
}

void close_material(void *) noexcept { close_material_editor(); }

/// The material editor's steps, as the document gate calls them.
AssetDocumentOps material_ops() noexcept {
  AssetDocumentOps ops{};
  ops.logChannel = kLogChannel;
  ops.finalize_gesture = [](void *) noexcept { finalize_pending_gesture(); };
  ops.open = &perform_open_material;
  ops.close = &close_material;
  ops.write = &write_material;
  ops.reload = &reload_material;
  return ops;
}

} // namespace

bool MaterialEditCommand::execute() noexcept {
  const bool restored =
      runtime::editor_restore_material(materialId, after, slotsAfter,
                                       overridesAfter) &&
      runtime::editor_set_material_parameters(materialId, parametersAfter);
  show_restored_material(materialId);
  return restored;
}

bool MaterialEditCommand::undo() noexcept {
  const bool restored =
      runtime::editor_restore_material(materialId, before, slotsBefore,
                                       overridesBefore) &&
      runtime::editor_set_material_parameters(materialId, parametersBefore);
  show_restored_material(materialId);
  return restored;
}

MaterialEditorState &material_editor_state() noexcept { return g_state; }

CommandHistory &material_editor_history() noexcept { return g_history; }

AssetDocumentRef material_editor_document() noexcept {
  AssetDocumentRef ref{};
  ref.kind = "Material";
  ref.document = &g_state;
  ref.history = &g_history;
  ref.ops = material_ops();
  return ref;
}

bool material_editor_is_dirty() noexcept {
  return asset_document_is_dirty(g_state, g_history);
}

void open_material_editor(const char *virtualPath) noexcept {
  asset_document_request_open(g_state, g_history, material_ops(),
                              virtualPath);
}

void request_close_material_editor() noexcept {
  asset_document_request_close(g_state, g_history, material_ops());
}

void close_material_editor() noexcept {
  asset_document_close(g_state, g_history, material_ops());
}

bool material_editor_prompt_open() noexcept {
  return g_state.unsavedPromptOpen;
}

void material_editor_prompt_choose_save() noexcept {
  asset_document_prompt_save(g_state, g_history, material_ops());
}

void material_editor_prompt_choose_discard() noexcept {
  asset_document_prompt_discard(g_state, material_ops());
}

void material_editor_prompt_choose_cancel() noexcept {
  asset_document_prompt_cancel(g_state);
}

/// Session-transition reset: drops all state without finalizing a gesture.
void reset_material_editor() noexcept {
  g_state = MaterialEditorState{};
  g_history.clear();
}

void material_editor_apply_frame(
    const renderer::Material &beforeFrameParams,
    const renderer::MaterialTextureSlots &beforeFrameSlots,
    bool anyFieldChangedThisFrame, bool anyItemActive,
    const renderer::MaterialParameterValues *beforeFrameParameters) noexcept {
  if (!g_state.open || !g_state.found) {
    return;
  }

  if (anyFieldChangedThisFrame) {
    if (!g_state.gestureActive) {
      begin_gesture(beforeFrameParams, beforeFrameSlots,
                    (beforeFrameParameters != nullptr) ? *beforeFrameParameters
                                                       : g_state.parameters);
    }
    static_cast<void>(runtime::editor_set_material_params(
        g_state.materialId, g_state.buffer, g_state.textureSlots));
    if ((beforeFrameParameters != nullptr) &&
        !renderer::same_authored_parameters(*beforeFrameParameters,
                                            g_state.parameters)) {
      static_cast<void>(runtime::editor_set_material_parameters(
          g_state.materialId, g_state.parameters));
    }
  }

  if (g_state.gestureActive && !anyItemActive) {
    finalize_pending_gesture();
  }
}

const renderer::ProgramParameterLayout *
material_editor_declared_parameters() noexcept {
  return runtime::editor_program_parameters(
      renderer::material_program_id(g_state.buffer));
}

bool save_material_editor() noexcept {
  return asset_document_save(g_state, g_history, material_ops(), false);
}

bool save_material_editor_overwrite() noexcept {
  return asset_document_save(g_state, g_history, material_ops(), true);
}

bool reload_material_editor_from_disk() noexcept {
  return asset_document_reload(g_state, material_ops());
}

} // namespace engine::editor
