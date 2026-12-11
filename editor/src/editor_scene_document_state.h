// The scene document's state as the editor session embeds it: the
// document's identity, dirty bookkeeping, the unsaved-change prompt, the
// native file dialog it waits on and the recent-scenes list. Data only;
// the operations on it are in editor_scene_document.h.

#pragma once

#include "engine/core/file_read.h"
#include "engine/core/platform.h"

#include "editor_recent_list.h"

#include <cstddef>
#include <cstdint>
#include <ctime>

namespace engine::editor {

constexpr std::size_t kMaxDocumentPathLength = 512U;
constexpr std::size_t kMaxDocumentDisplayNameLength = 128U;
constexpr std::size_t kMaxRecentScenes = 10U;
static_assert(kMaxDocumentPathLength == kMaxRecentPathLength,
              "a scene path fits the recent list whole");

/// Enumerates a document action deferred behind the unsaved-change prompt.
/// What the unsaved-change prompt holds back: SwitchProject leaves this
/// project for the one in pendingOpenPath (the hub when it is empty).
enum class PendingSceneAction : std::uint8_t {
  None,
  New,
  NewFromTemplate,
  OpenPath,
  Quit,
  SwitchProject
};

/// Enumerates the outstanding native file dialog kind, if any.
enum class SceneDialogKind : std::uint8_t { None, Open, SaveAs };

/// Recent Scenes' list hooks: an entry is still worth offering while it
/// names a file once resolved (recent_scene_os_path), and the list lives in
/// the open project's per-user data directory (none with no project open).
bool recent_scene_entry_is_file(const char *entry) noexcept;
bool recent_scenes_directory(char *out, std::size_t capacity) noexcept;

/// Owns scene-document identity, dirty bookkeeping, the unsaved-change
/// confirm prompt, the recent-scenes list, and which native file dialog
/// the session waits on. Embedded in EditorSession. The platform holds a
/// dialog's answer until its ticket is taken, and a retired session
/// abandons its ticket, so a path chosen for a session that has ended can
/// never be opened or saved by a later one.
struct SceneDocumentState final {
  char path[kMaxDocumentPathLength] = {};
  bool hasPath = false;
  char displayName[kMaxDocumentDisplayNameLength] = "Untitled Scene";
  std::uint64_t savedHistoryToken = 0U;
  // A world mutation the history could not record (command allocation
  // failed after the edit reached the world): the document reads dirty
  // until a save or a content replacement clears it.
  bool unrecordedEdit = false;

  bool unsavedPromptOpen = false;
  PendingSceneAction pendingAction = PendingSceneAction::None;
  char pendingOpenPath[kMaxDocumentPathLength] = {};

  // The dialog the session waits on, or kNoFileDialog.
  core::FileDialogTicket activeDialog = core::kNoFileDialog;
  SceneDialogKind dialogPendingKind = SceneDialogKind::None;
  // True when the outstanding SaveAs dialog exists only to satisfy a
  // pendingAction continuation armed from the unsaved-change prompt
  // (untitled document, user chose Save); false for a direct File > Save
  // As with no follow-up action.
  bool dialogContinuesPendingAction = false;

  // The scenes opened or saved last in this project, per user, as Godot,
  // Unity and Unreal keep them. Each is stored as its recent_scene_entry,
  // so one file has one entry however its path was spelled.
  RecentList recentScenes{"editor_recent_scenes.json", "scenes",
                          kMaxRecentScenes, &recent_scene_entry_is_file,
                          &recent_scenes_directory};

  char lastSaveError[kMaxDocumentPathLength + 64U] = {};
  // When this session last saved the document, on the wall clock; 0 while
  // it has not been saved since it was opened or created.
  std::time_t savedAt = 0;

  // What the document's file held when it was opened or last saved. A Save
  // compares the file with it first, so a file changed on disk since --
  // a pull, a regeneration -- is not silently written over; the author
  // chooses Overwrite, Reload or Save As instead.
  core::FileFingerprint diskFingerprint{};
  bool diskConflictOpen = false;
  // Set by Overwrite: the next Save writes whatever the file now holds.
  bool overwriteDiskConflict = false;
  // Set when a session starts inside a project: its startup scene opens
  // on the first frame with a world, once.
  bool startupScenePending = false;
};

} // namespace engine::editor
