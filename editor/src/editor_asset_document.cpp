// Implements the asset document gate declared in editor_asset_document.h:
// dirty tracking against the document's own history, the unsaved-change
// prompt in front of closing or switching, and the disk check before a
// save.

#include "editor_asset_document.h"

#include <cstdio>
#include <cstring>

#include "engine/core/logging.h"
#include "engine/runtime/scene_serializer.h"

namespace engine::editor {

namespace {

void finalize_gesture(const AssetDocumentOps &ops) noexcept {
  if (ops.finalize_gesture != nullptr) {
    ops.finalize_gesture(ops.context);
  }
}

/// Arms the unsaved-change prompt in front of `action`.
void arm_pending_action(AssetDocument &document, PendingDocumentAction action,
                        const char *path) noexcept {
  document.pendingAction = action;
  document.pendingOpenPath[0] = '\0';
  if (path != nullptr) {
    std::snprintf(document.pendingOpenPath, sizeof(document.pendingOpenPath),
                  "%s", path);
  }
  document.unsavedPromptOpen = true;
}

/// Carries out the armed action and clears the prompt; runs once the prompt
/// resolved in favor of going on (Save succeeded, or Discard).
void continue_pending_action(AssetDocument &document,
                             const AssetDocumentOps &ops) noexcept {
  const PendingDocumentAction action = document.pendingAction;
  char path[sizeof(document.pendingOpenPath)] = {};
  std::snprintf(path, sizeof(path), "%s", document.pendingOpenPath);
  document.pendingAction = PendingDocumentAction::None;
  document.pendingOpenPath[0] = '\0';
  document.unsavedPromptOpen = false;
  if ((action == PendingDocumentAction::Close) && (ops.close != nullptr)) {
    ops.close(ops.context);
  } else if ((action == PendingDocumentAction::OpenPath) &&
             (ops.open != nullptr)) {
    ops.open(ops.context, path);
  }
}

/// False, with diskConflict and lastSaveError set, when the file is no
/// longer what the document last read or wrote. A file deleted since is no
/// conflict: writing it again loses nothing.
bool disk_unchanged(AssetDocument &document,
                    const AssetDocumentOps &ops) noexcept {
  core::FileFingerprint onDisk{};
  const core::FileReadResult read =
      runtime::document_fingerprint(document.virtualPath, &onDisk);
  const bool unreadable = (read == core::FileReadResult::Unreadable);
  if (!unreadable && (!onDisk.exists || (onDisk == document.diskFingerprint))) {
    return true;
  }
  document.diskConflict = true;
  std::snprintf(document.lastSaveError, sizeof(document.lastSaveError),
                unreadable ? "%.200s could not be read to check it for "
                             "outside changes; Overwrite or Reload from Disk"
                           : "%.200s changed on disk since it was opened; "
                             "Overwrite or Reload from Disk",
                document.virtualPath);
  core::log_message(core::LogLevel::Warning, ops.logChannel,
                    document.lastSaveError);
  return false;
}

} // namespace

void asset_document_clear(AssetDocument &document) noexcept {
  const AssetDocument cleared{};
  document = cleared;
}

bool asset_document_is_dirty(const AssetDocument &document,
                             const CommandHistory &history) noexcept {
  if (!document.open || !document.found) {
    return false;
  }
  return document.gestureActive || document.unrecordedEdit ||
         (history.current_token() != document.savedHistoryToken);
}

void asset_document_mark_saved(AssetDocument &document,
                               const CommandHistory &history) noexcept {
  document.savedHistoryToken = history.current_token();
  document.unrecordedEdit = false;
  document.diskFingerprint = core::FileFingerprint{};
  static_cast<void>(runtime::document_fingerprint(document.virtualPath,
                                                  &document.diskFingerprint));
  document.diskConflict = false;
}

void asset_document_request_open(AssetDocument &document,
                                 const CommandHistory &history,
                                 const AssetDocumentOps &ops,
                                 const char *virtualPath) noexcept {
  if ((virtualPath == nullptr) || (virtualPath[0] == '\0') ||
      (document.open &&
       (std::strcmp(document.virtualPath, virtualPath) == 0)) ||
      document.unsavedPromptOpen) {
    // Re-opening the open asset keeps its buffer, unsaved edits and all;
    // and one deferred action at a time: a prompt already on screen
    // decides the open asset's fate first.
    return;
  }
  finalize_gesture(ops);
  if (asset_document_is_dirty(document, history)) {
    arm_pending_action(document, PendingDocumentAction::OpenPath, virtualPath);
    return;
  }
  if (ops.open != nullptr) {
    ops.open(ops.context, virtualPath);
  }
}

void asset_document_request_close(AssetDocument &document,
                                  const CommandHistory &history,
                                  const AssetDocumentOps &ops) noexcept {
  if (!document.open || document.unsavedPromptOpen) {
    return;
  }
  finalize_gesture(ops);
  if (asset_document_is_dirty(document, history)) {
    arm_pending_action(document, PendingDocumentAction::Close, nullptr);
    return;
  }
  if (ops.close != nullptr) {
    ops.close(ops.context);
  }
}

void asset_document_close(AssetDocument &document, CommandHistory &history,
                          const AssetDocumentOps &ops) noexcept {
  finalize_gesture(ops);
  document.open = false;
  document.undoTarget = false;
  document.unsavedPromptOpen = false;
  document.pendingAction = PendingDocumentAction::None;
  document.pendingOpenPath[0] = '\0';
  history.clear();
  document.savedHistoryToken = history.current_token();
  document.unrecordedEdit = false;
}

bool asset_document_save(AssetDocument &document, const CommandHistory &history,
                         const AssetDocumentOps &ops, bool overwrite) noexcept {
  if (!document.open || !document.found) {
    return false;
  }
  finalize_gesture(ops);
  if ((!overwrite && !disk_unchanged(document, ops)) ||
      (ops.write == nullptr) || !ops.write(ops.context)) {
    return false;
  }
  document.lastSaveError[0] = '\0';
  asset_document_mark_saved(document, history);
  return true;
}

bool asset_document_reload(AssetDocument &document,
                           const AssetDocumentOps &ops) noexcept {
  if (!document.open) {
    return false;
  }
  finalize_gesture(ops);
  if ((ops.reload == nullptr) || !ops.reload(ops.context)) {
    std::snprintf(document.lastSaveError, sizeof(document.lastSaveError),
                  "%.200s could not be read again; the Log says why",
                  document.virtualPath);
    return false;
  }
  document.lastSaveError[0] = '\0';
  return true;
}

void asset_document_prompt_save(AssetDocument &document,
                                const CommandHistory &history,
                                const AssetDocumentOps &ops) noexcept {
  // A failed save keeps the prompt armed, lastSaveError set, so the user
  // can retry, discard or cancel.
  if (document.unsavedPromptOpen &&
      asset_document_save(document, history, ops, false)) {
    continue_pending_action(document, ops);
  }
}

void asset_document_prompt_discard(AssetDocument &document,
                                   const AssetDocumentOps &ops) noexcept {
  if (!document.unsavedPromptOpen) {
    return;
  }
  if (!asset_document_reload(document, ops)) {
    char message[400] = {};
    std::snprintf(message, sizeof(message),
                  "discarded edits to %s could not be reverted from disk; "
                  "the live record keeps them until the file is reloaded",
                  document.virtualPath);
    core::log_message(core::LogLevel::Warning, ops.logChannel, message);
  }
  continue_pending_action(document, ops);
}

void asset_document_prompt_cancel(AssetDocument &document) noexcept {
  document.pendingAction = PendingDocumentAction::None;
  document.pendingOpenPath[0] = '\0';
  document.unsavedPromptOpen = false;
}

} // namespace engine::editor
