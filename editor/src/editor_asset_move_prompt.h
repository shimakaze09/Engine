// Declares the state of the Assets panel's Move To prompt, which the
// editor session holds; editor_asset_move.h opens and draws it.

#pragma once

#include <cstddef>

namespace engine::editor {

/// Longest path a move takes, terminator included.
inline constexpr std::size_t kAssetMovePathBytes = 512U;

/// The Assets panel's Move To prompt: the entry being moved and the
/// folder typed for it.
struct AssetMovePrompt final {
  bool openRequested = false;
  char from[kAssetMovePathBytes] = {};
  char folder[kAssetMovePathBytes] = {};
  /// Why the last Move was refused, shown until the folder changes.
  char error[1024] = {};
};

} // namespace engine::editor
