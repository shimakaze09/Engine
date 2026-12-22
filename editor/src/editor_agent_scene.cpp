// Implements an agent's scene_open and scene_save in the editor, declared
// in editor_agent_scene.h, over the scene document's own open and save.

#include "editor_agent_scene.h"

#include <cstdio>

#include "editor_commands.h"
#include "editor_multi_edit.h"
#include "editor_scene_document.h"
#include "editor_session.h"
#include "engine/core/vfs.h"
#include "engine/runtime/sim_control.h"

namespace engine::editor {

namespace {

using runtime::AgentSceneOpen;

/// Records the edits a person is still making, so they count as changes to
/// the scene.
void commit_open_gestures() noexcept {
  inspector_commit_pending_edit();
  multi_edit_commit_gesture();
  gizmo_commit_gesture();
}

/// The file the project path `path` names, in `osPath`; false, with why in
/// `outReason`, when the World is not the scene document's to replace or
/// save now, or the path is too long.
bool scene_file(const char *path, char (&osPath)[kMaxDocumentPathLength],
                char *outReason, std::size_t capacity) noexcept {
  if (!world_can_load_scene()) {
    std::snprintf(outReason, capacity, "%s",
                  "the editor is still stopping Play; run it again");
    return false;
  }
  if (!core::vfs_resolve_os_path(path, osPath, sizeof(osPath))) {
    std::snprintf(outReason, capacity, "%s",
                  "the path does not name a file the project can hold");
    return false;
  }
  return true;
}

} // namespace

AgentSceneOpen open_agent_scene(const char *path, bool discardChanges,
                                char *outReason,
                                std::size_t capacity) noexcept {
  const PlayState play = editor_session().playState;
  // A held run opens the scene without waiting for a step, paused or not.
  if ((play == PlayState::Paused) && !runtime::simulation_held()) {
    std::snprintf(outReason, capacity, "%s",
                  "Play is paused, so the scene would open only once it "
                  "resumes; run action play.pause to resume it, or action "
                  "play.play_stop to stop it");
    return AgentSceneOpen::Refused;
  }
  if (play != PlayState::Stopped) {
    return AgentSceneOpen::InPlay;
  }
  char osPath[kMaxDocumentPathLength] = {};
  if (!scene_file(path, osPath, outReason, capacity)) {
    return AgentSceneOpen::Refused;
  }
  commit_open_gestures();
  if (!discardChanges && scene_document_is_dirty()) {
    std::snprintf(outReason, capacity, "%s",
                  "the open scene has unsaved changes; save them with action "
                  "file.save or scene_save, or pass discard true to drop "
                  "them");
    return AgentSceneOpen::Refused;
  }
  if (!perform_scene_open(osPath)) {
    std::snprintf(outReason, capacity, "%s",
                  "the scene did not load, and the open one is unchanged; "
                  "the log says why");
    return AgentSceneOpen::Refused;
  }
  return AgentSceneOpen::Opened;
}

bool save_agent_scene(const char *path, char *outReason,
                      std::size_t capacity) noexcept {
  if (editor_session().playState != PlayState::Stopped) {
    std::snprintf(outReason, capacity, "%s",
                  "in Play the World is the game's, not the scene; run "
                  "action play.play_stop first");
    return false;
  }
  char osPath[kMaxDocumentPathLength] = {};
  if (!scene_file(path, osPath, outReason, capacity)) {
    return false;
  }
  commit_open_gestures();
  if (!perform_scene_save_as(osPath)) {
    std::snprintf(outReason, capacity, "%s", scene_document_last_error());
    return false;
  }
  return true;
}

} // namespace engine::editor
