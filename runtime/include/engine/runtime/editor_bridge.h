// The function-pointer bridge the runtime reaches the editor through, its
// registration, the loading stages it hands the editor, and whether the
// game has the author's focus. The editor's requests of the runtime's
// assets are engine/runtime/editor_asset_service.h.

#pragma once

#include <cstddef>
#include <cstdint>

#include "engine/core/entity.h"
#include "engine/renderer/command_buffer.h"
#include "engine/runtime/loading_progress.h"

namespace engine::core {
struct PlatformEvent;
} // namespace engine::core

namespace engine::runtime {

class World;

/// One change of the editor's play state, recorded when the author causes
/// it. Comparing the play state across two frames can only ever express
/// the net change, so a frame carrying Play, Stop and Play again looks
/// identical to one carrying nothing: the session that ended between them
/// never gets its end hooks. Recording each change keeps them all, in the
/// order they happened.
///
/// Resume is a return from Paused, distinct from Start, so the end and
/// begin hooks of a session are not dispatched around a pause.
enum class PlayTransition : std::uint8_t { Start, Stop, Pause, Resume };

/// What the editor did with an agent's scene_open.
enum class AgentSceneOpen : std::uint8_t {
  Opened,  ///< The scene is open, as the editor's scene document.
  Refused, ///< Nothing changed; the reason was written.
  InPlay,  ///< Nothing was done: the World is the running game's, so the
           ///< runtime opens the scene as a script's load does.
};

/// Function-pointer bridge the runtime uses to reach the editor. Initialize,
/// shutdown, new-frame, and render callbacks run with the render context
/// current. Initialize takes no window: the editor finds the platform
/// window itself, so core hands no SDL object across its public API.
struct EditorBridge final {
  bool (*initialize)() noexcept = nullptr;
  void (*shutdown)() noexcept = nullptr;
  // Begins the editor's frame once the frame's scene is collected and
  // before its views are drawn: the debug lines it queues are this frame's,
  // those `render` queues the next one's. `interpolationAlpha` is how far
  // through the last fixed step the views show the World
  // (interpolated_world_matrix): 1, its end, while nothing plays.
  void (*new_frame)(float interpolationAlpha) noexcept = nullptr;
  void (*render)(float frameMs, float utilizationPct) noexcept = nullptr;
  // Every polled platform event, before gameplay input sees it. The
  // editor hands event.native to its ImGui SDL3 backend.
  void (*process_event)(const core::PlatformEvent &event) noexcept = nullptr;
  void (*set_world)(World *world) noexcept = nullptr;
  bool (*is_playing)() noexcept = nullptr;
  bool (*is_paused)() noexcept = nullptr;
  bool (*wants_capture_keyboard)() noexcept = nullptr;
  bool (*wants_capture_mouse)() noexcept = nullptr;
  // True at most once per Step click while paused: the pipeline consumes
  // the request and simulates exactly one fixed step that frame.
  bool (*consume_step_request)() noexcept = nullptr;
  // Called instead of an immediate quit on a Quit event; true lets the
  // runtime quit right away (the editor has nothing to protect), false
  // means the editor has an edit to take in or an unsaved-change question
  // open, and will request the quit itself once that resolves. Null
  // behaves as true.
  bool (*handle_quit_request)() noexcept = nullptr;
  // Takes the oldest play transition the editor has recorded and returns
  // true, or returns false when none is queued. The pipeline drains this
  // once per frame and dispatches each transition in turn. Null means the
  // bridge records none, and the pipeline falls back to the single net
  // change is_playing/is_paused can express.
  bool (*consume_play_transition)(PlayTransition *outTransition) noexcept =
      nullptr;
  // Called once for each drained Stop, right after the session's end
  // hooks: the editor restores the pre-play world here, so the hooks saw
  // the world the session ended in. Null means the bridge owes nothing.
  void (*complete_play_stop)() noexcept = nullptr;
  // The editor's Scene view for this frame: fills its camera and pixel
  // size and returns true while its panel is shown, false (or null) for
  // no Scene view. The pipeline culls and renders it beside the Game view.
  bool (*scene_view)(renderer::RenderViewDesc *outView) noexcept = nullptr;
  // Whether the Game view is shown this frame. False skips rendering it
  // (the back buffer is still cleared for the editor UI); null means shown.
  bool (*game_view_visible)() noexcept = nullptr;
  // Called once when the run ends fatally (a fatal frame, or a device
  // fatal inside the renderer), before the World is torn down: saves a
  // recovery copy of the unsaved scene and writes its path into `outPath`.
  // False when there was nothing unsaved or the copy could not be written
  // (the editor logs which). Null means nothing to save.
  bool (*write_recovery_copy)(char *outPath,
                              std::size_t capacity) noexcept = nullptr;
  // True while the game has the author's attention: playing or paused,
  // the Game view focused, no text field taking keys. A game's cursor mode
  // holds only then. Null means never.
  bool (*game_has_focus)() noexcept = nullptr;
  // Bracket an agent's scene edit (entity_create, entity_set,
  // entity_delete) so the editor records it as one undo step while it is
  // not in Play. begin captures the entity `persistentId` names and its
  // subtree (kInvalidPersistentId before a create) and returns whether the
  // editor is recording; end records the change to the entity now named
  // `persistentId` (a create's new id), or drops the capture when
  // `applied` is false. Main thread; null means no recording.
  bool (*begin_agent_edit)(core::PersistentId persistentId) noexcept =
      nullptr;
  void (*end_agent_edit)(core::PersistentId persistentId,
                         bool applied) noexcept = nullptr;
  // An agent's scene_open and scene_save of the project path `path`. While
  // the editor is not in Play the World is its scene document's, so the
  // editor opens and saves it, and what it saves to next, its undo history
  // and Recent Scenes follow; opening refuses to drop unsaved changes
  // unless `discardChanges`, and saving is refused in Play. Neither waits
  // for a person; a refusal writes why into `outReason`. Main thread, the
  // World in its Input phase; null leaves the World to the runtime, whose
  // it is in the player.
  AgentSceneOpen (*open_agent_scene)(const char *path, bool discardChanges,
                                     char *outReason,
                                     std::size_t capacity) noexcept = nullptr;
  bool (*save_agent_scene)(const char *path, char *outReason,
                           std::size_t capacity) noexcept = nullptr;
  // Draws and presents one loading-screen frame naming `stage`, while a
  // run opens and before its first frame (present_loading_stage). Main thread, render context
  // current; null shows no loading screen.
  void (*present_loading)(LoadingStage stage) noexcept = nullptr;
};

/// Capacity a recovery copy's path is written into.
inline constexpr std::size_t kRecoveryPathCapacity = 512U;

/// Sets the requested value for editor bridge.
void set_editor_bridge(const EditorBridge *bridge) noexcept;
/// Registered bridge instance, or nullptr when no editor is linked.
const EditorBridge *editor_bridge() noexcept;
/// Hands `stage` to `bridge`'s present_loading, which draws and presents
/// one loading frame. Nothing with a null bridge or hook: a run with no
/// editor (the player, a test) shows no loading screen. Main thread, with
/// the render context current.
void present_loading_stage(const EditorBridge *bridge,
                           LoadingStage stage) noexcept;
/// Whether the running game has the player's attention, so its cursor mode
/// should hold: the window has focus and, under an editor, the bridge's
/// game_has_focus says so. With no editor the window is the game. Main
/// thread only.
bool game_has_focus(const EditorBridge *bridge) noexcept;

} // namespace engine::runtime
