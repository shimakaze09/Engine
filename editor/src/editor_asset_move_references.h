// Declares the documents an editor move rewrites, as Godot's FileSystem
// dock updates a moved file's dependents: every scene, prefab, material
// or controller the catalog's reference index says names a moved asset,
// the open scene and the project file. Each is read and rewritten in
// memory before the files move (content::rewrite_document_paths), so a
// document that cannot be rewritten refuses the move with nothing
// changed; once the files moved, they are written as one transaction.
// An open scene the move rewrites is saved first if it has unsaved
// changes and reopened after, as Godot saves and reloads it.

#pragma once

#include <cstddef>
#include <memory>

#include "engine/content/asset_references.h"
#include "engine/runtime/asset_relocation.h"

namespace engine::editor {

/// Longest document path a rewrite holds, terminator included.
inline constexpr std::size_t kMoveDocumentPathBytes = 512U;
/// Most documents one move rewrites; a move whose assets more name is
/// refused rather than half rewritten.
inline constexpr std::size_t kMaxMoveRewrites = 256U;

/// One document the move rewrites.
struct DocumentRewrite final {
  /// Where the document is once the files moved: its new place when the
  /// move carries it too.
  char osPath[kMoveDocumentPathBytes] = {};
  /// What it held, written back if the transaction fails.
  std::unique_ptr<char[]> original{};
  std::size_t originalSize = 0U;
  content::RewrittenDocument rewritten{};
};

/// What a move rewrites.
struct ReferenceRewritePlan final {
  std::unique_ptr<DocumentRewrite[]> documents{};
  std::size_t count = 0U;
  /// Whether the open scene is rewritten or moved, and the path to
  /// reopen it from.
  bool reopenScene = false;
  char reopenPath[kMoveDocumentPathBytes] = {};
};

/// Plans the rewrites `move` needs, saving the open scene first when it
/// names a moved asset and has unsaved changes. False, with the reason in
/// `message`, when a document cannot be rewritten
/// (AssetMoveRefusal::ReferencesBlocked).
bool plan_reference_rewrites(const runtime::AssetMove &move,
                             ReferenceRewritePlan *plan, char *message,
                             std::size_t messageSize) noexcept;

/// Writes every planned document through a staged atomic replace, once the
/// files moved. On a failure, writes back what the documents written so
/// far held and returns false naming the one that failed in `message`.
bool commit_reference_rewrites(const ReferenceRewritePlan &plan, char *message,
                               std::size_t messageSize) noexcept;

/// Reopens the open scene the plan rewrote or moved, from its new path.
void reopen_rewritten_scene(const ReferenceRewritePlan &plan) noexcept;

} // namespace engine::editor
