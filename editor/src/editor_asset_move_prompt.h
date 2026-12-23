// Declares the state of the Assets panel's Move To and Rename prompt,
// which the editor session holds; editor_asset_move.h opens and draws it.

#pragma once

#include <cstddef>

namespace engine::editor {

/// Longest path a move takes, terminator included.
inline constexpr std::size_t kAssetMovePathBytes = 512U;

/// The Assets panel's Move To or Rename prompt: the entry being moved, by
/// its path on disk, and the folder chosen or the new name typed for it.
struct AssetMovePrompt final {
  bool openRequested = false;
  /// A rename in place (the name field) rather than a move (the folder).
  bool rename = false;
  /// The entry is a folder, whose name has no extension to keep.
  bool isFolder = false;
  char from[kAssetMovePathBytes] = {};
  /// By its path in the project, such as assets/props.
  char folder[kAssetMovePathBytes] = {};
  char name[kAssetMovePathBytes] = {};
  /// Why the last attempt was refused, shown until the field changes.
  char error[1024] = {};
  /// Gives the field the keyboard: when the prompt opens, and after a
  /// refusal, since Enter ends the field's editing.
  bool focusField = false;
};

} // namespace engine::editor
