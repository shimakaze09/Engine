// Declares the editor's Move: a source, or a folder of assets, moved to
// another folder of the project with every reference to it kept and
// nothing recooked (decision 0031). The asset packer moves the files
// (asset_packer --move), run to completion on the main thread as Unity's
// AssetDatabase.MoveAsset completes before it returns; then the session's
// catalog records and loaded entries follow under the ids they had
// (runtime::editor_relocate_moved_assets), and the Assets panel's index is
// rebuilt. asset_move gives an agent the same move (decision 0027).

#pragma once

#include <cstddef>
#include <cstdint>
#include <expected>

namespace engine::editor {

/// Longest path a move takes, terminator included.
inline constexpr std::size_t kAssetMovePathBytes = 512U;
/// How long the packer may take to move the files before it is ended.
inline constexpr std::uint32_t kAssetMoveTimeoutMs = 600000U;

/// Why a move did not happen. Every one of these leaves the project's
/// files and the session as they were.
enum class AssetMoveRefusal : std::uint8_t {
  /// A path is empty or does not fit, or nothing is at `from`.
  NoSuchAsset,
  /// The move carries an asset something names by its path (a script, or
  /// a controller or clip a document names), which it would break.
  NamedByPath,
  /// No asset packer where ENGINE_ASSET_PACKER names one, nor beside the
  /// editor.
  NoPacker,
  /// The packer refused the move: a rename, a destination that exists, a
  /// file whose cook reads another left behind. Its message says which.
  Refused,
  /// The packer could not copy every file and put back what it had.
  CopyFailed,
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
  /// The files are at the destination, but the packer could not remove
  /// every original; its message, logged, names what is left.
  bool originsLeft = false;
};

/// A move that did not happen, and the packer's or the editor's reason.
struct AssetMoveFailure final {
  AssetMoveRefusal refusal = AssetMoveRefusal::PackerFailed;
  char message[1024] = {};
};

/// Moves the file or folder at OS path `from` to `to`, both under the
/// project's asset root: a file keeps its name, a folder may take a new
/// one. Main thread; blocks while the packer copies.
std::expected<AssetMoveResult, AssetMoveFailure>
move_project_asset(const char *from, const char *to) noexcept;

/// The Assets panel's Move To prompt: the entry being moved and the
/// folder typed for it.
struct AssetMovePrompt final {
  bool openRequested = false;
  char from[kAssetMovePathBytes] = {};
  char folder[kAssetMovePathBytes] = {};
  /// Why the last Move was refused, shown until the folder changes.
  char error[1024] = {};
};

/// Opens `prompt` for the file or folder at OS path `from`, with its
/// current folder in the field.
void open_asset_move_prompt(AssetMovePrompt *prompt, const char *from) noexcept;

/// Draws `prompt` while it is open. Move (or Enter) moves the entry into
/// the folder typed; a refusal keeps the prompt open with the reason.
void draw_asset_move_prompt(AssetMovePrompt *prompt) noexcept;

/// Registers asset_move, which moves a project file or folder and returns
/// how many catalogued assets moved with it. False when the console
/// refuses it.
bool register_asset_move_command() noexcept;

} // namespace engine::editor
