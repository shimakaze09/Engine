// Declares scripting types and APIs for the Engine Lua scripting system.

#pragma once

#include <cstddef>
#include <cstdint>

#include "engine/core/entity.h"
#include "engine/core/simulation_clock.h"

namespace engine::runtime {
class World;
} // namespace engine::runtime

namespace engine::scripting {

struct GameBindingState;

/// Function-pointer bridge the runtime installs so the animation Lua
/// bindings reach the animation system without an upward link dependency
/// (scripting never links engine_runtime).
struct AnimationScriptBridge final {
  bool (*queueParam)(core::Entity entity, const char *name,
                     float value) noexcept = nullptr;
  std::size_t (*firedEventCount)() noexcept = nullptr;
  bool (*firedEventAt)(std::size_t index, core::Entity *outEntity,
                       const char **outName) noexcept = nullptr;
};

/// Installs (or, with a default-constructed bridge, clears) the animation
/// bridge the Lua animation bindings call through.
void set_animation_script_bridge(const AnimationScriptBridge &bridge) noexcept;

/// Initializes the owning system for scripting.
bool initialize_scripting() noexcept;
/// Shuts down the owning system for scripting.
void shutdown_scripting() noexcept;
/// Sets the requested value for default mesh asset id.
void set_default_mesh_asset_id(std::uint64_t assetId) noexcept;

// Set AssetIds for built-in procedural shape meshes.  Any id equal to 0 means
// that shape is unavailable and spawn_shape("name",...) will fall back to the
// default mesh.
void set_builtin_mesh_ids(std::uint64_t planeMesh, std::uint64_t cubeMesh,
                          std::uint64_t sphereMesh, std::uint64_t cylinderMesh,
                          std::uint64_t capsuleMesh,
                          std::uint64_t pyramidMesh) noexcept;

/// Publishes the simulation clock Lua reads through engine.delta_time(),
/// engine.elapsed_time() and engine.frame_count() and that timers and
/// coroutines advance by. The pipeline publishes it at the start of every
/// frame and again once the frame's fixed steps are decided; a change of
/// frame index refills the shared per-frame Lua instruction budget.
void set_simulation_clock(const core::SimulationClock &clock) noexcept;
/// The clock last published (the zero clock before any publication and
/// after a run ends).
const core::SimulationClock &simulation_clock() noexcept;

// Load and execute a script file. Returns false and logs on error.
bool load_script(const char *path) noexcept;

// Call a named global function with no args, no return value.
// Returns false if function doesn't exist or errors.
bool call_script_function(const char *name) noexcept;

// Call a named global function with one float argument, no return value.
// Returns false if function doesn't exist or errors.
bool call_script_function_float(const char *name, float arg) noexcept;

// Debugger breakpoint controls (used by DAP transport).
void debugger_clear_breakpoints() noexcept;
/// Clears only one source file's breakpoints (DAP per-source replace).
void debugger_clear_breakpoints_for_source(const char *file) noexcept;
/// Adds a DAP breakpoint; false when the breakpoint table is full.
bool debugger_add_breakpoint(const char *file, int line) noexcept;

// Dispatch Lua on_collision(entityA, entityB) for each pair in pairData.
// pairData is an array of [entityA, entityB, ...] generation-bearing
// entity values (the physics CollisionDispatchFn contract); pairCount is
// the number of pairs (not element count). Handlers receive the recorded
// identities: a participant no longer alive under its recorded generation
// arrives as nil, never as an entity that recycled its index.
// No-op if the scripting system is not initialised or no handlers are present.
void dispatch_physics_callbacks(const core::Entity *pairData,
                                std::size_t pairCount) noexcept;

// Dispatch Lua trigger handlers for each begin/end event: pairData is
// [trigger, other, ...] and entered[i] is 1 for a begin, 0 for an end (the
// physics TriggerDispatchFn contract). Handlers receive (trigger, other,
// "enter" or "exit"); a participant no longer alive under its recorded
// generation arrives as nil. No-op without a VM or registered handlers.
void dispatch_trigger_callbacks(const core::Entity *pairData,
                                const std::uint8_t *entered,
                                std::size_t eventCount) noexcept;

// Dispatch registered Lua handlers and the global on_anim_event fallback
// for every animation event fired by the last fixed-step animation update.
void dispatch_animation_event_callbacks() noexcept;

// Tick all active timers; call once per frame before on_update.
void tick_timers() noexcept;
/// Runs the callbacks of the timers the pipeline's per-step advance
/// marked as due. The pipeline calls this once per frame.
void dispatch_timers() noexcept;

// Tick all active coroutines; call once per frame before on_update.
void tick_coroutines() noexcept;

// Apply queued script-side world mutations. Call once per frame while the
// world is in Input phase.
void flush_deferred_mutations() noexcept;

// Clear all active coroutines (called on stop/reload).
void clear_coroutines() noexcept;

// Release Lua timer callback registry refs and clear the bound world's
// timers (called on stop/reload and on every scene transition so no timer
// closure outlives the world it was scheduled against).
void clear_timers() noexcept;

// Retire every Lua-created entity pool (called on stop/reload and on every
// scene transition so pool slots don't leak and stale pool ids can't alias
// a replacement-world pool of the same slot number).
void clear_entity_pools() noexcept;

// Introspection: live Lua timer-callback registry refs / allocated entity
// pool slots. Exercised by scene-transition regression tests; a correct
// transition drains both to zero.
std::size_t active_timer_ref_count() noexcept;
std::size_t active_entity_pool_count() noexcept;

// Scene operation query — engine.cpp polls these after each fixed-step batch.
bool has_pending_scene_op() noexcept;
/// True when the pending op is a scene load.
bool pending_scene_op_is_load() noexcept;
/// True when the pending op is a new-scene request.
bool pending_scene_op_is_new() noexcept;
/// Path argument of the pending scene op ("" when none).
const char *get_pending_scene_path() noexcept;
/// Drops the pending scene op without applying it.
void clear_pending_scene_op() noexcept;
/// Queues a scene load exactly like Lua's engine.load_scene (player mode
/// boots the configured startup scene through the same transition path);
/// false when the path fails jail/length validation.
bool request_scene_load(const char *path) noexcept;

// Begin watching a Lua script file for changes (hot-reload). A path
// outside the VFS jail (absolute, a drive, a backslash or a '..' segment)
// is refused with a logged Error and the watch table left unchanged.
void watch_script_file(const char *path) noexcept;
/// Count of scripts currently in the hot-reload watch table; unchanged by
/// a rejected (over-long or jailed) watch_script_file call.
std::size_t watched_script_count() noexcept;
/// File-timestamp polls the entity script module cache has made since
/// scripting initialized. A dispatch frame polls each cached module at
/// most once however many entities share it; tests pin the cadence
/// with the delta between frames.
std::uint64_t entity_script_mtime_polls() noexcept;

// Reload changed watched scripts atomically; failed execution restores all
// previous top-level global bindings.
void check_script_reload() noexcept;

// --- Per-entity script dispatch (ScriptComponent) ---
// Each entity with a ScriptComponent lists up to eight behaviours, each a Lua
// script file that returns a module table, called in list order. The
// canonical hooks are on_begin_play(self), on_tick(self, dt),
// on_fixed_tick(self, dt), on_end_play(self), on_save_state(self), and
// on_reload(self, state); legacy on_start/on_update/on_end names remain
// fallbacks. `self` is an opaque, generation-checked handle to the entity.
// Multiple entities may share the same script file; one entity runs a script
// at most once.
//
// Each behaviour has its own lifecycle. A disabled behaviour is neither begun
// nor ticked. One enabled after its entity began play begins before its first
// tick. A behaviour whose hook fails is faulted alone and gets nothing more
// until its script reloads; the entity's others run on. on_end_play reaches
// exactly the behaviours that began, a since-disabled one included.
//
// A changed module file reloads under the same transaction as the main
// script: its chunk's top-level bindings and effects commit only once it
// has run cleanly and returned a module table, so a broken save leaves
// nothing behind and the old module keeps serving. The live instances'
// (behaviours running that script that are enabled or have begun)
// on_save_state hooks run only after that, when the swap is certain, and
// on_reload receives what they returned. A broken save is tried once and
// again only when the file changes.
//
// on_tick cadence: on_tick is a per-rendered-frame callback, not a
// per-fixed-step one. It fires exactly once per frame that advanced
// simulation, before that frame's fixed steps, with dt equal to the total
// time simulated that frame — the sum of every catch-up fixed step folded
// into it, not one call per step. A frame that runs three fixed steps calls
// on_tick once with dt = 3 * kFixedDeltaSeconds, the same way physics and
// animation each run three times that frame but transform propagation only
// publishes once. Re-entrant per-step dispatch would multiply gameplay
// callbacks and their deferred mutations; passing the bare fixed delta
// instead of the summed time made timers and script-driven motion run slow
// under catch-up. on_fixed_tick is the per-fixed-step callback.

// Load all unique script files referenced by ScriptComponents in the world and
// call module.on_begin_play(self) for each enabled behaviour. Call once on
// Play start.
void dispatch_entity_scripts_start() noexcept;

// Dispatch on_begin_play for entities that need it (newly created), in the
// World's Input phase, so a callback may spawn and mutate like any other
// script code. The pending set is snapshotted before any callback runs;
// entities a callback spawns begin play in a later pass of the same call,
// up to a bounded pass count, after which the rest wait for the next call.
// Marks begin_play done once every enabled behaviour has begun; a failed
// module load leaves the entity pending and retries that behaviour under
// the mtime-gated attempt budget, while the ones that loaded begin now.
void dispatch_entity_scripts_begin_play(runtime::World *world) noexcept;

// Dispatch on_end_play(self) to the begun behaviours of entities pending
// deferred destruction.
void dispatch_entity_scripts_end_play(runtime::World *world) noexcept;

// Restore pending reload state, then call module.on_tick(self, dt) for every
// enabled behaviour of every scripted entity. Call once per rendered frame
// that advanced simulation (not once per fixed step); dt is the frame's
// total simulated time — see the on_tick cadence note above.
void dispatch_entity_scripts_update(float dt) noexcept;

// Call module.on_fixed_tick(self, dt) for every enabled behaviour of every
// scripted entity, with dt the fixed step. Call once per fixed step, in
// step order, while that step's input snapshot is current (see
// core::advance_input_step), so the input queries a hook makes answer for
// its own step, and between the previous step's physics and this step's,
// so a hook reads what the step before it simulated and its writes reach
// its own step's physics. A module without the hook is skipped.
void dispatch_entity_scripts_fixed_update(float dt) noexcept;

// Call module.on_end_play(self) for every behaviour that began play, on
// every scripted entity. Call once when Play transitions to Stopped.
void dispatch_entity_scripts_end() noexcept;

// Call module.on_end_play(self) for every begun behaviour in the outgoing
// world, immediately before a script-driven scene transition
// (engine.load_scene/engine.new_scene) commits its replacement content;
// same dispatch as dispatch_entity_scripts_end but additionally
// rejects a handler's own load_scene/new_scene call and defers rather than
// applies any world mutation the handler triggers, so a reentrant handler
// cannot corrupt the transition already in flight. Call once from
// process_pending_scene_op, before the outgoing world's content is
// replaced or cleared.
void dispatch_entity_scripts_end_for_transition() noexcept;

// Drop all cached entity script modules and unclaimed reload state.
void clear_entity_script_modules() noexcept;

// Reset every run-scoped scripting state (entity scripts, pools, timers,
// coroutines, deferred mutations, game state, watched scripts) while the VM
// stays alive; EnginePipeline::teardown calls it so no run residue survives
// into a later pipeline run.
void reset_run_state() noexcept;

// Bind (or with nullptr unbind) the pipeline-owned game-binding state the
// Lua game bindings act on. While unbound they fall back to a
// scripting-local instance so standalone/test use keeps working; the bound
// pointer must outlive every dispatch, including editor Stop's VM recycle.
void bind_game_state(GameBindingState *state) noexcept;

// --- Sandbox configuration ---
// Enable or disable enforcing the two limits below. The unsafe libraries
// (io, os, debug, package) are never opened, whatever this is set to.
void set_sandbox_enabled(bool enabled) noexcept;
/// Returns whether is sandbox enabled.
bool is_sandbox_enabled() noexcept;

// CPU instruction budget per frame (kDefaultInstructionLimit in
// script_limits.h until set), shared across all dispatches,
// coroutines, and hooks; refilled when the published clock's frame index
// changes (0 = unlimited).
void set_instruction_limit(int limit) noexcept;
/// Current per-frame shared Lua instruction cap (0 = unlimited).
int get_instruction_limit() noexcept;

// Memory limit for the Lua allocator in bytes (0 = unlimited;
// kDefaultMemoryLimit in script_limits.h until set).
void set_memory_limit(std::size_t limit) noexcept;
/// Current Lua allocator byte cap (0 = unlimited).
std::size_t get_memory_limit() noexcept;
/// Bytes currently allocated by the scripting VM (accounted from state
/// creation; reset by shutdown_scripting).
std::size_t get_memory_used() noexcept;

} // namespace engine::scripting
