// Declares the editor's Move and Rename: a source, or a folder of assets,
// moved to another folder of the project with every reference to it kept
// and nothing recooked, or renamed in its folder, which recooks a source
// under its new name (decision 0031). A reimport that is running finishes
// first, since the packer may move the files it reads and writes. The
// documents that name a moved asset by its path are planned
// (editor_asset_move_references.h); the asset packer moves the files
// (asset_packer --move), run to completion on the main thread as Unity's
// AssetDatabase.MoveAsset completes before it returns; the documents are
// rewritten as one transaction; then the reimports still waiting, what the
// editor has open, selected and listed (editor_asset_move_follow.h) and
// the session's catalog records and loaded entries follow, the last under
// the ids they had (runtime::editor_relocate_moved_assets), the Assets
// panel's index is rebuilt and a rewritten open scene is reopened.
// asset_move gives an agent the same move (decision 0027).

#pragma once

#include <cstddef>
#include <cstdint>
#include <expected>

#include "editor_asset_move_prompt.h"

namespace engine::editor {

class ReimportQueue;

/// How long the packer may take to move the files before it is ended.
inline constexpr std::uint32_t kAssetMoveTimeoutMs = 600000U;

/// Why a move did not happen. Every one of these leaves the project's
/// files and the session as they were, except that an open scene the move
/// would rewrite was saved first if it had unsaved changes.
enum class AssetMoveRefusal : std::uint8_t {
  /// A path is empty or does not fit, or nothing is at `from`.
  NoSuchAsset,
  /// A document naming a moved asset by its path cannot be rewritten: the
  /// open scene names one while playing or before it has a path, or fails
  /// to save; a document cannot be read or is not JSON; or more documents
  /// name them than one move rewrites.
  ReferencesBlocked,
  /// A rewritten document could not be written; the ones written were
  /// restored and the files moved back.
  DocumentWriteFailed,
  /// No asset packer where ENGINE_ASSET_PACKER names one, nor beside the
  /// editor.
  NoPacker,
  /// The packer refused the move: a rename into another folder, a
  /// destination that exists, a file whose cook reads another left
  /// behind. Its message says which.
  Refused,
  /// The packer could not copy every file and put back what it had.
  CopyFailed,
  /// A renamed source did not cook under its new name, a surface with no
  /// shader compiler to cook it among them; the packer put back what it
  /// had, so the source and its cooked set are as they were.
  CookFailed,
  /// The packer did not start, ran past the timeout, or failed otherwise.
  PackerFailed,
};

/// A move that happened.
struct AssetMoveResult final {
  /// Catalogued assets that now answer at their new path, under the id
  /// they had.
  std::size_t relocated = 0U;
  /// Catalogued assets whose record could not follow; each was logged, and
  /// the next project open finds them where they are.
  std::size_t refused = 0U;
  /// Documents whose paths to a moved asset were rewritten: scenes,
  /// prefabs, materials, controllers and the project file.
  std::size_t rewritten = 0U;
  /// The files are at the destination, but some originals are still
  /// there: the packer could not remove them, or they were saved during
  /// the move. Its message, logged, names each.
  bool originsLeft = false;
};

/// A move that did not happen, and the packer's or the editor's reason.
struct AssetMoveFailure final {
  AssetMoveRefusal refusal = AssetMoveRefusal::PackerFailed;
  char message[1024] = {};
};

/// Moves the file or folder at OS path `from` to `to`, both under the
/// project's asset root: a file keeps its name in another folder, or
/// takes a new one with its extension in the same folder, which recooks
/// it; a folder may take a new name. `queue` holds the session's
/// reimports: the running one finishes before the files move, and the
/// ones waiting for a moved source cook it where it went. Main thread;
/// blocks while that reimport runs and the packer copies and cooks.
std::expected<AssetMoveResult, AssetMoveFailure>
move_project_asset(ReimportQueue &queue, const char *from,
                   const char *to) noexcept;

/// Opens `prompt` for the file or folder at OS path `from`, with the
/// project path of its current folder in the field, "" when it is in no
/// folder of the project.
void open_asset_move_prompt(AssetMovePrompt *prompt, const char *from) noexcept;

/// Opens `prompt` to rename the file or folder at OS path `from`, with
/// its current name in the field.
void open_asset_rename_prompt(AssetMovePrompt *prompt,
                              const char *from) noexcept;

/// Writes to `out` the path the entry at `from` takes when renamed to
/// `name` in its folder. False, `out` untouched, when `name` is empty,
/// "." or "..", holds a path separator, or the path does not fit.
bool asset_rename_destination(const char *from, const char *name, char *out,
                              std::size_t size) noexcept;

/// Draws `prompt` while it is open. A move lists the project's folders to
/// pick one from under the field it can be typed in. Move or Rename (or
/// Enter) moves the entry into that folder, or renames it to the name
/// typed, through move_project_asset with `queue`; a refusal keeps the
/// prompt open with the reason.
void draw_asset_move_prompt(AssetMovePrompt *prompt,
                            ReimportQueue &queue) noexcept;

/// Registers asset_move, which moves a project file or folder through
/// move_project_asset with `queue`, which must outlive it, and returns how
/// many catalogued assets moved with it. False when `queue` is null or the
/// console refuses it.
bool register_asset_move_command(ReimportQueue *queue) noexcept;

} // namespace engine::editor
