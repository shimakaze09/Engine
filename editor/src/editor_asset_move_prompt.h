// Declares the state of the Assets panel's Move To and Rename prompt,
// which the editor session holds; editor_asset_move.h opens and draws it.

#pragma once

#include <cstddef>

namespace engine::editor {

/// Longest path a move takes, terminator included.
inline constexpr std::size_t kAssetMovePathBytes = 512U;

/// The Assets panel's Move To or Rename prompt: the entry being moved,
/// and the folder or the new name typed for it.
struct AssetMovePrompt final {
  bool openRequested = false;
  /// A rename in place (the name field) rather than a move (the folder).
  bool rename = false;
  char from[kAssetMovePathBytes] = {};
  char folder[kAssetMovePathBytes] = {};
  char name[kAssetMovePathBytes] = {};
  /// Why the last attempt was refused, shown until the field changes.
  char error[1024] = {};
};

} // namespace engine::editor
