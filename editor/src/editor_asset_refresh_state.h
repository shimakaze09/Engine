// Holds what the editor knows of the files in the open project's asset folder
// and when it looks at them next, as EditorSession embeds it. What is done with
// it is in editor_asset_refresh.h; the components that one builds on reach it
// through takeInNow.

#pragma once

#include <cstdint>
#include <optional>
#include <vector>

#include "engine/content/asset_metadata.h"

namespace engine::editor {

/// What the editor knows of the asset folder's files.
struct AssetRefreshState final {
  /// Whether this session has looked at the folder yet.
  bool started = false;
  /// The folder's signature when it was last taken in, as the project's
  /// opening does first; nothing when it could not be read, or not all of it
  /// could be taken in yet.
  std::optional<std::uint64_t> taken{};
  /// The signature the last look found when it was another one: the change is
  /// taken in once the next look finds the same, so a copy has ended by then.
  std::optional<std::uint64_t> met{};
  /// When a change that never settles is taken in as it is; 0 while there is
  /// none.
  std::uint64_t takeInByNs = 0U;
  /// When to look for a change next, on the monotonic clock; 0 for not
  /// before the window gets the focus.
  std::uint64_t lookAtNs = 0U;
  /// The author was in another program, so the looks do not wait for the
  /// imports that are left, which change the folder too.
  bool wasAway = false;
  /// An author asked, so the folder is taken in whether it changed or not.
  bool asked = false;
  /// Imports made files the asset index does not list, and when it may next
  /// be rebuilt for them while more are left.
  bool indexBehind = false;
  std::uint64_t indexAtNs = 0U;
  /// The folder was taken in since the author was last told which assets
  /// documents use though their file is gone.
  bool missingUntold = false;
  /// The assets the author was told of, for as long as that is so.
  std::vector<content::AssetId> missing{};
  /// Takes the folder in at once, after the cook that is running, whether or
  /// not the scene plays; null until the first frame with a project.
  void (*takeInNow)() noexcept = nullptr;
};

} // namespace engine::editor
