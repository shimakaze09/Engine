// Moves the editor between Stopped, Playing and Paused: snapshots and
// rebuilds the World for a session, restores it at Stop, and queues each
// transition for the runtime.

#include "editor_play_mode.h"

#include <cstddef>
#include <cstdio>
#include <memory>
#include <new>

#include "editor_commands.h"
#include "editor_console_capture.h"
#include "editor_live_edit.h"
#include "editor_multi_edit.h"
#include "editor_panel_windows.h"
#include "editor_session.h"
#include "editor_view_drag.h"
#include "engine/core/logging.h"
#include "engine/runtime/scene_serializer.h"
#include "engine/runtime/world.h"

namespace engine::editor {

namespace {

/// Records one play-state change for the runtime to drain. A full queue
/// means the runtime has not run a frame in sixteen author actions, which
/// it cannot do while the editor is drawing; dropping the newest keeps the
/// order of what is already queued, and the log says it happened.
void record_play_transition(runtime::PlayTransition transition) noexcept {
  EditorSession &session = editor_session();
  if (session.playTransitionCount >= EditorSession::kMaxPlayTransitions) {
    core::log_message(core::LogLevel::Warning, "editor",
                      "play transition queue full; dropped a transition");
    return;
  }
  const std::size_t slot =
      (session.playTransitionHead + session.playTransitionCount) %
      EditorSession::kMaxPlayTransitions;
  session.playTransitions[slot] = transition;
  ++session.playTransitionCount;
}

/// Rebuilds the attached World from the snapshot Play just took, so the
/// session runs on the World a load produces -- the one Stop restores and
/// the player starts from -- and never on storage shaped by the edit
/// history: a delete reorders component arrays, and contact resolution,
/// the state hash and script dispatch all walk storage. Unreal's
/// play-in-editor likewise duplicates the editor world rather than
/// playing on it. The selection follows its entities by persistent id.
/// False, with the World unchanged, when the snapshot does not load.
bool rebuild_world_for_play() noexcept {
  EditorSession &session = editor_session();
  // The primary is always the last member, so restoring in member order
  // brings it back as the primary.
  const std::size_t memberCount =
      selection_epoch_valid() ? session.selectedEntityCount : 0U;
  std::unique_ptr<runtime::PersistentId[]> selectedIds(
      (memberCount > 0U) ? new (std::nothrow) runtime::PersistentId[memberCount]
                         : nullptr);
  std::size_t keptCount = 0U;
  if (selectedIds != nullptr) {
    for (std::size_t i = 0U; i < memberCount; ++i) {
      const runtime::Entity member = session.selectedEntities[i];
      if (session.world->is_alive(member)) {
        selectedIds[keptCount] = session.world->persistent_id(member);
        ++keptCount;
      }
    }
  }
  if (!runtime::load_scene(*session.world, session.playSnapshotBuffer.get(),
                           session.playSnapshotSize)) {
    return false;
  }
  clear_entity_selection();
  for (std::size_t i = 0U; i < keptCount; ++i) {
    const runtime::Entity member =
        session.world->find_entity_by_persistent_id(selectedIds[i]);
    if (member != runtime::kInvalidEntity) {
      select_entity(member, i > 0U);
    }
  }
  return true;
}

/// Prepares a play session from Stopped: records open gestures, snapshots
/// the authored World and rebuilds it from that snapshot. False, with an
/// Error logged and nothing started, when either step fails.
bool begin_fresh_play_session() noexcept {
  // Authored edits still open as gestures are recorded before the
  // snapshot so Stop restores a state the history accounts for; a
  // gizmo drag cannot span Play, so it is dropped.
  inspector_commit_pending_edit();
  multi_edit_commit_gesture();
  gizmo_abandon_gesture();
  if (!capture_play_snapshot()) {
    core::log_message(core::LogLevel::Error, "editor",
                      "failed to capture pre-play scene snapshot");
    return false;
  }
  if (!rebuild_world_for_play()) {
    core::log_message(core::LogLevel::Error, "editor",
                      "play refused: the scene could not be rebuilt from "
                      "its own snapshot, so Stop could not restore it");
    editor_session().hasPlaySnapshot = false;
    return false;
  }
  // Fresh play session: a prior session's live-edit baselines/queued
  // apply-to-authored entries must never leak into this one.
  reset_live_edit_state();
  return true;
}

} // namespace

void start_play_mode() noexcept {
  if (editor_session().world == nullptr) {
    return;
  }

  if (editor_session().worldRestoreFailed) {
    core::log_message(core::LogLevel::Warning, "editor",
                      "play blocked after a failed Stop restore: Save As "
                      "to export the preserved world, or New/Open to "
                      "replace it");
    return;
  }

  if (editor_session().playState == PlayState::Playing) {
    return;
  }

  if ((editor_session().playState == PlayState::Stopped) &&
      editor_session().playStopPending) {
    // Stop then Play before the pipeline finished the Stop: the world is
    // still the play-time one, and the pending restore brings back the
    // authored state this session must start from. The snapshot already
    // holds it, and the queued apply-to-authored edits still belong to
    // the restore, so nothing is captured or reset here; the pipeline
    // drains Stop (end hooks, restore) before this Start.
  } else if ((editor_session().playState == PlayState::Stopped) &&
             !begin_fresh_play_session()) {
    return;
  }

  // Recorded before the state changes so the queue reads in the order the
  // author acted: a resume carries no session hooks, a fresh Play does.
  record_play_transition((editor_session().playState == PlayState::Paused)
                             ? runtime::PlayTransition::Resume
                             : runtime::PlayTransition::Start);
  editor_session().playState = PlayState::Playing;
  editor_session().stepRequested = false;
  // Play brings the Game view forward, opening it when it was closed, so
  // the game has the input focus, and a Scene view camera drag lets the
  // mouse go for it.
  cancel_view_drag(editor_session().sceneDrag);
  show_panel(EditorPanel::Game);
  // "Current session" in the Console's filter reads as "since I hit Play."
  console_capture_begin_session();
  core::log_message(core::LogLevel::Trace, "editor", "play");
}

void pause_play_mode() noexcept {
  EditorSession &session = editor_session();
  if (session.world == nullptr) {
    return;
  }
  if (session.playState == PlayState::Paused) {
    // Pause is a toggle, as in other editors: pressed again it resumes
    // the same session, without the Play button's focus change or new
    // console session.
    record_play_transition(runtime::PlayTransition::Resume);
    session.playState = PlayState::Playing;
    session.stepRequested = false;
    core::log_message(core::LogLevel::Trace, "editor", "resume");
    return;
  }
  if (session.playState != PlayState::Playing) {
    return;
  }

  record_play_transition(runtime::PlayTransition::Pause);
  session.playState = PlayState::Paused;
  core::log_message(core::LogLevel::Trace, "editor", "pause");
}

void stop_play_mode() noexcept {
  if ((editor_session().world == nullptr) ||
      (editor_session().playState == PlayState::Stopped)) {
    return;
  }

  record_play_transition(runtime::PlayTransition::Stop);
  editor_session().playState = PlayState::Stopped;
  editor_session().stepRequested = false;
  if (panel_shown(EditorPanel::Scene)) {
    show_panel(EditorPanel::Scene);
  }
  editor_session().playStopPending = true;
  // A gesture opened against the play-time world must not record against
  // the world the restore will bring back.
  inspector_abandon_pending_edit();
  gizmo_abandon_gesture();
  core::log_message(core::LogLevel::Trace, "editor", "stop");
}

void finish_play_stop() noexcept {
  EditorSession &session = editor_session();
  if (!session.playStopPending) {
    return;
  }
  session.playStopPending = false;
  if (session.world == nullptr) {
    return;
  }

  bool restored = true;

  if (!session.hasPlaySnapshot || (session.playSnapshotSize == 0U)) {
    core::log_message(core::LogLevel::Warning, "editor",
                      "stop requested without pre-play snapshot");
    restored = false;
  } else if (session.playSnapshotWorld != session.world) {
    core::log_message(core::LogLevel::Warning, "editor",
                      "play snapshot belongs to a different world; discarded");
    session.hasPlaySnapshot = false;
    session.playSnapshotSize = 0U;
    session.playSnapshotWorld = nullptr;
    restored = false;
  } else if (!runtime::load_scene(*session.world,
                                  session.playSnapshotBuffer.get(),
                                  session.playSnapshotSize)) {
    // Scene loading is transactional, so the live world is intact after a
    // failed restore; keep it and the snapshot for recovery/diagnostics
    // instead of destroying the only remaining copy of the user's work.
    core::log_message(core::LogLevel::Error, "editor",
                      "failed to restore pre-play scene snapshot; the play "
                      "world is preserved");
    clear_entity_selection();
    restored = false;
  } else {
    clear_entity_selection();
  }
  session.worldRestoreFailed = !restored;

  if (restored) {
    // Authored state is back; any "Apply to authored value" queued during
    // Play now replays as ordinary undoable edits against it
    // instead of the transient live-edit values that just got discarded
    // by the restore above. Also drops every live-edit baseline -- a new
    // Play session starts tracking fresh regardless.
    const std::size_t appliedCount = replay_pending_authored_applies();
    if (appliedCount > 0U) {
      char message[96] = {};
      std::snprintf(message, sizeof(message),
                    "applied %zu live edit(s) to the authored scene",
                    appliedCount);
      core::log_message(core::LogLevel::Info, "editor", message);
    }
  }
}

bool consume_play_transition(runtime::PlayTransition *outTransition) noexcept {
  EditorSession &session = editor_session();
  if ((outTransition == nullptr) || (session.playTransitionCount == 0U)) {
    return false;
  }
  *outTransition = session.playTransitions[session.playTransitionHead];
  session.playTransitionHead =
      (session.playTransitionHead + 1U) % EditorSession::kMaxPlayTransitions;
  --session.playTransitionCount;
  return true;
}

} // namespace engine::editor
