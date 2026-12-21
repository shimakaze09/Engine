// Implements the document rewrites of an editor move, declared in
// editor_asset_move_references.h.

#include "editor_asset_move_references.h"

#include <cstdio>
#include <cstring>
#include <new>
#include <utility>

#include "editor_asset_index.h"
#include "editor_scene_document.h"
#include "editor_session.h"
#include "engine/core/atomic_file.h"
#include "engine/core/file_read.h"
#include "engine/core/logging.h"
#include "engine/core/vfs.h"
#include "engine/engine.h"
#include "engine/runtime/editor_asset_service.h"
#include "engine/runtime/scene_serializer.h"

namespace engine::editor {

namespace {

constexpr const char *kLogChannel = "editor.move";

/// A candidate document's virtual path: wide enough for the open scene's,
/// which need not fit the catalog's narrower limit.
constexpr std::size_t kVirtualPathBytes = kMoveDocumentPathBytes;

bool map_moved(const char *path, char *out, std::size_t size,
               void *user) noexcept {
  return runtime::editor_moved_asset_path(
      *static_cast<const runtime::AssetMove *>(user), path, out, size);
}

/// Returns false, so a refusal that has written its reason with
/// std::snprintf reads as one statement.
constexpr bool refused(int) noexcept { return false; }

/// The open scene's virtual path, and whether its document names it by
/// one rather than by an OS path.
struct OpenScene final {
  char virtualPath[kMoveDocumentPathBytes] = {};
  bool namedVirtually = false;
};

OpenScene open_scene() noexcept {
  OpenScene scene{};
  const char *path = scene_document_path();
  if (asset_virtual_path(path, scene.virtualPath, sizeof(scene.virtualPath))) {
    return scene;
  }
  scene.namedVirtually = true;
  std::snprintf(scene.virtualPath, sizeof(scene.virtualPath), "%s", path);
  return scene;
}

/// Whether the open world names an asset `move` carries, read from the
/// scene it would save.
bool world_names_moved_asset(const runtime::AssetMove &move) noexcept {
  const runtime::World *world = editor_session().world;
  std::unique_ptr<char[]> text{};
  std::size_t size = 0U;
  content::RewrittenDocument rewritten{};
  return (world != nullptr) && runtime::save_scene(*world, &text, &size) &&
         content::rewrite_document_paths(
             text.get(), size, &map_moved,
             const_cast<runtime::AssetMove *>(&move), &rewritten) &&
         (rewritten.rewritten > 0U);
}

/// Decides whether the open scene is reopened after the move, saving it
/// first when it has unsaved changes the move would otherwise lose.
bool plan_open_scene(const runtime::AssetMove &move, ReferenceRewritePlan *plan,
                     char *message, std::size_t size) noexcept {
  const OpenScene scene = open_scene();
  char movedTo[kMoveDocumentPathBytes] = {};
  const bool moved = scene_document_has_path() &&
                     runtime::editor_moved_asset_path(move, scene.virtualPath,
                                                      movedTo, sizeof(movedTo));
  if (!moved && !world_names_moved_asset(move)) {
    return true;
  }
  if (!scene_document_has_path() || !world_is_editable()) {
    return refused(std::snprintf(
        message, size,
        "the open scene names an asset the move carries; %s first",
        scene_document_has_path() ? "stop playing" : "save the scene"));
  }
  if (scene_document_is_dirty() && !perform_scene_save()) {
    return refused(std::snprintf(message, size,
                                 "the open scene could not be saved: %s",
                                 scene_document_last_error()));
  }
  plan->reopenScene = true;
  const char *reopen = moved ? movedTo : scene_document_path();
  if (moved && !scene.namedVirtually) {
    return core::vfs_resolve_os_path(movedTo, plan->reopenPath,
                                     sizeof(plan->reopenPath)) ||
           refused(std::snprintf(message, size, "%s has no place on disk",
                                 movedTo));
  }
  std::snprintf(plan->reopenPath, sizeof(plan->reopenPath), "%s", reopen);
  return true;
}

/// Reads the document at OS path `osPath` and plans its rewrite into
/// `plan`, writing it after the move to `afterPath`. A document that names
/// nothing moved is left out.
bool plan_document(const runtime::AssetMove &move, const char *osPath,
                   const char *afterPath, ReferenceRewritePlan *plan,
                   char *message, std::size_t size) noexcept {
  constexpr std::size_t kCapacity = content::kMaxReferencingDocumentBytes + 1U;
  std::unique_ptr<char[]> text(new (std::nothrow) char[kCapacity]);
  std::size_t length = 0U;
  if ((text == nullptr) ||
      (core::read_whole_file(osPath, text.get(), kCapacity, &length) !=
       core::FileReadResult::Ok)) {
    return refused(std::snprintf(
        message, size, "%s cannot be read to rewrite the paths it names",
        osPath));
  }
  DocumentRewrite &entry = plan->documents[plan->count];
  if (!content::rewrite_document_paths(text.get(), length, &map_moved,
                                       const_cast<runtime::AssetMove *>(&move),
                                       &entry.rewritten)) {
    return refused(
        std::snprintf(message, size,
                      "%s names a moved asset and could not be rewritten "
                      "(not JSON, or a new path too long)",
                      osPath));
  }
  if (entry.rewritten.rewritten == 0U) {
    entry = DocumentRewrite{};
    return true;
  }
  std::snprintf(entry.osPath, sizeof(entry.osPath), "%s", afterPath);
  entry.original = std::move(text);
  entry.originalSize = length;
  ++plan->count;
  return true;
}

/// Plans the rewrite of the catalogued document at `virtualPath`, which
/// the move may carry too.
bool plan_catalogued(const runtime::AssetMove &move, const char *virtualPath,
                     ReferenceRewritePlan *plan, char *message,
                     std::size_t size) noexcept {
  char osPath[kMoveDocumentPathBytes] = {};
  char movedTo[kMoveDocumentPathBytes] = {};
  char afterPath[kMoveDocumentPathBytes] = {};
  if (!core::vfs_resolve_os_path(virtualPath, osPath, sizeof(osPath))) {
    return refused(std::snprintf(message, size,
                                 "%s names a moved asset and has no place "
                                 "on disk",
                                 virtualPath));
  }
  const bool moved = runtime::editor_moved_asset_path(move, virtualPath,
                                                      movedTo, sizeof(movedTo));
  if (moved &&
      !core::vfs_resolve_os_path(movedTo, afterPath, sizeof(afterPath))) {
    return refused(
        std::snprintf(message, size, "%s has no place on disk", movedTo));
  }
  return plan_document(move, osPath, moved ? afterPath : osPath, plan, message,
                       size);
}

/// The documents that may name a moved asset: what the reference index
/// lists, and the open scene, whose last save the index may not hold yet.
std::size_t candidate_documents(const runtime::AssetMove &move,
                                char (*paths)[kVirtualPathBytes]) noexcept {
  std::size_t count = runtime::editor_moved_asset_referrers(
      move, &paths[0][0], kVirtualPathBytes, kMaxMoveRewrites);
  if ((count >= kMaxMoveRewrites) || !scene_document_has_path()) {
    return count;
  }
  // A scene saved outside the mounted assets is no catalogued document.
  const OpenScene scene = open_scene();
  char osPath[kMoveDocumentPathBytes] = {};
  if (!core::vfs_resolve_os_path(scene.virtualPath, osPath, sizeof(osPath))) {
    return count;
  }
  for (std::size_t i = 0U; i < count; ++i) {
    if (std::strcmp(paths[i], scene.virtualPath) == 0) {
      return count;
    }
  }
  std::snprintf(paths[count], kVirtualPathBytes, "%s", scene.virtualPath);
  return count + 1U;
}

} // namespace

bool plan_reference_rewrites(const runtime::AssetMove &move,
                             ReferenceRewritePlan *plan, char *message,
                             std::size_t messageSize) noexcept {
  // One slot per candidate, plus the project file.
  plan->documents.reset(new (std::nothrow)
                            DocumentRewrite[kMaxMoveRewrites + 1U]);
  std::unique_ptr<char[][kVirtualPathBytes]> paths(
      new (std::nothrow) char[kMaxMoveRewrites][kVirtualPathBytes]);
  if ((plan->documents == nullptr) || (paths == nullptr)) {
    return refused(
        std::snprintf(message, messageSize, "out of memory planning the move"));
  }
  if (!plan_open_scene(move, plan, message, messageSize)) {
    return false;
  }
  const std::size_t count = candidate_documents(move, paths.get());
  if (count > kMaxMoveRewrites) {
    return refused(
        std::snprintf(message, messageSize,
                      "more than %zu documents name the assets it carries",
                      kMaxMoveRewrites));
  }
  for (std::size_t i = 0U; i < count; ++i) {
    if (!plan_catalogued(move, paths[i], plan, message, messageSize)) {
      return false;
    }
  }
  const char *project = active_config().projectFile;
  return (project == nullptr) || (project[0] == '\0') ||
         plan_document(move, project, project, plan, message, messageSize);
}

bool commit_reference_rewrites(const ReferenceRewritePlan &plan, char *message,
                               std::size_t messageSize) noexcept {
  for (std::size_t i = 0U; i < plan.count; ++i) {
    const DocumentRewrite &entry = plan.documents[i];
    if (core::atomic_write_file(entry.osPath, entry.rewritten.text.get(),
                                entry.rewritten.size)) {
      continue;
    }
    for (std::size_t back = 0U; back < i; ++back) {
      const DocumentRewrite &done = plan.documents[back];
      if (!core::atomic_write_file(done.osPath, done.original.get(),
                                   done.originalSize)) {
        core::log_path_diagnostic(core::LogLevel::Error, kLogChannel,
                                  done.osPath,
                                  "asset move: a rewritten document could "
                                  "not be put back; it names the new paths");
      }
    }
    return refused(std::snprintf(message, messageSize,
                                 "%s could not be written", entry.osPath));
  }
  return true;
}

void reopen_rewritten_scene(const ReferenceRewritePlan &plan) noexcept {
  if (plan.reopenScene && !perform_scene_open(plan.reopenPath)) {
    core::log_path_diagnostic(core::LogLevel::Error, kLogChannel,
                              plan.reopenPath,
                              "asset move: the open scene could not be "
                              "reopened after the move; open it again");
  }
}

} // namespace engine::editor
