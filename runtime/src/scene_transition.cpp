// Applies the scene operation a script queued (load a scene, or start a
// new empty one) at the frame's commit point, and drops the scripting
// state that pointed into the outgoing World.

#include "engine/runtime/engine_pipeline.h"

#include <cstdio>

#include "engine/core/logging.h"
#include "engine/runtime/scene_serializer.h"
#include "engine/scripting/scripting.h"

namespace engine::runtime {

namespace {

/// Declared scene-transition reset order:
/// (0) on_end_play — load_scene/reset_world call this back once the
/// transition is guaranteed to commit but before it destructively touches
/// the outgoing world, so every outgoing scripted entity still alive and
/// callable receives on_end_play, matching editor Stop and pre-existing
/// destroy-driven EndPlay; (1) commit the replacement world — staged
/// load_scene or reset_world, which already resets the world-owned
/// managers in their declared order; (2) clear the outgoing scene's coroutines,
/// timer callback refs, entity pools, and per-entity script modules so no
/// stale entity identity or Lua reference can act on the new world
/// (globals persist by contract as the cross-scene handoff channel; the
/// World-owned TimerManager was already reset in step 1, but only these
/// scripting-side calls drop the Lua registry refs and pool slots that
/// point at it); (3) clear the pending op. A failed load skips
/// every reset, including step 0, and leaves the World and every scripting
/// state unchanged; only the request itself is consumed (see
/// process_pending_scene_op).
void dispatch_outgoing_scene_end_play() noexcept {
  scripting::dispatch_entity_scripts_end_for_transition();
}

} // namespace

/// Processes a queued script scene operation, if one exists. A request is
/// attempted exactly once: a load that fails is consumed with one
/// diagnostic naming the path, because the request carries no new
/// evidence from one frame to the next and retrying it every active frame
/// would repeat the same file open, parse and error at frame rate. The
/// live World stays as it was; a script (or the player boot) re-requests
/// the load when it has reason to expect a different outcome.
bool process_pending_scene_op(World &world) noexcept {
  if (!scripting::has_pending_scene_op()) {
    return true;
  }

  bool processed = false;
  if (scripting::pending_scene_op_is_load()) {
    const char *scenePath = scripting::get_pending_scene_path();
    if ((scenePath != nullptr) &&
        runtime::load_scene(world, scenePath,
                            &dispatch_outgoing_scene_end_play)) {
      processed = true;
    } else {
      char message[400] = {};
      std::snprintf(message, sizeof(message),
                    "failed to process pending scene load '%s'; the "
                    "request is dropped and the current scene stays live",
                    (scenePath != nullptr) ? scenePath : "");
      core::log_message(core::LogLevel::Error, "engine", message);
      scripting::clear_pending_scene_op();
      return false;
    }
  } else if (scripting::pending_scene_op_is_new()) {
    runtime::reset_world(world, &dispatch_outgoing_scene_end_play);
    processed = true;
  }

  if (processed) {
    scripting::clear_coroutines();
    scripting::clear_timers();
    scripting::clear_entity_pools();
    scripting::clear_entity_script_modules();
    scripting::clear_pending_scene_op();
  }
  return processed;
}

} // namespace engine::runtime
