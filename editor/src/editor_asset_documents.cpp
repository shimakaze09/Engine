// Implements the editor's list of asset documents declared in
// editor_asset_documents.h.

#include "editor_asset_documents.h"

#include <cstdio>

#include "editor_material_edit.h"
#include "editor_particle_edit.h"
#include "editor_post_profile_edit.h"
#include "editor_session.h"
#include "engine/core/vfs.h"

namespace engine::editor {

std::size_t editor_asset_documents(AssetDocumentRef *out,
                                   std::size_t capacity) noexcept {
  if ((out == nullptr) || (capacity < kEditorAssetDocumentCount)) {
    return 0U;
  }
  out[0] = material_editor_document();
  out[1] = particle_editor_document(editor_session().particleEditor);
  out[2] = value_document_ref(editor_session().postProfileEditor);
  return kEditorAssetDocumentCount;
}

bool any_asset_document_dirty() noexcept {
  AssetDocumentRef documents[kEditorAssetDocumentCount] = {};
  const std::size_t count =
      editor_asset_documents(documents, kEditorAssetDocumentCount);
  for (std::size_t i = 0U; i < count; ++i) {
    if (asset_document_is_dirty(*documents[i].document,
                                *documents[i].history)) {
      return true;
    }
  }
  return false;
}

AssetDocumentRef asset_document_undo_target() noexcept {
  AssetDocumentRef documents[kEditorAssetDocumentCount] = {};
  const std::size_t count =
      editor_asset_documents(documents, kEditorAssetDocumentCount);
  for (std::size_t i = 0U; i < count; ++i) {
    if (documents[i].document->open && documents[i].document->undoTarget) {
      return documents[i];
    }
  }
  return AssetDocumentRef{};
}

AssetDocumentRef asset_document_save_target() noexcept {
  const AssetDocumentRef target = asset_document_undo_target();
  if ((target.document != nullptr) &&
      asset_document_is_dirty(*target.document, *target.history)) {
    return target;
  }
  return AssetDocumentRef{};
}

void find_moved_document() noexcept {
  const auto takeInNow = editor_session().assetRefresh.takeInNow;
  if (takeInNow != nullptr) {
    takeInNow();
  }
}

bool save_editor_document(const AssetDocumentRef &ref,
                          bool overwrite) noexcept {
  if (!core::vfs_file_exists(ref.document->virtualPath)) {
    find_moved_document();
  }
  return asset_document_save(*ref.document, *ref.history, ref.ops, overwrite);
}

void prompt_save_editor_document(const AssetDocumentRef &ref) noexcept {
  if (!core::vfs_file_exists(ref.document->virtualPath)) {
    find_moved_document();
  }
  asset_document_prompt_save(*ref.document, *ref.history, ref.ops);
}

bool save_dirty_asset_documents(char *error, std::size_t errorSize) noexcept {
  AssetDocumentRef documents[kEditorAssetDocumentCount] = {};
  const std::size_t count =
      editor_asset_documents(documents, kEditorAssetDocumentCount);
  for (std::size_t i = 0U; i < count; ++i) {
    AssetDocumentRef &ref = documents[i];
    if (asset_document_is_dirty(*ref.document, *ref.history) &&
        !save_editor_document(ref, false)) {
      if ((error != nullptr) && (errorSize > 0U)) {
        std::snprintf(error, errorSize, "%s", ref.document->lastSaveError);
      }
      return false;
    }
  }
  return true;
}

} // namespace engine::editor
