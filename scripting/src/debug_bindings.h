// Declares private Lua profiler, debugger, and hook-state bindings.

#pragma once

struct lua_State;

namespace engine::scripting {

/// Lua binding: Lua engine.profiler_enable(enabled).
int lua_engine_profiler_enable(lua_State *state) noexcept;
/// Lua binding: Lua engine.profiler_reset().
int lua_engine_profiler_reset(lua_State *state) noexcept;
/// Lua binding: Lua engine.profiler_get_count(name).
int lua_engine_profiler_get_count(lua_State *state) noexcept;
/// Lua binding: Lua engine.debugger_enable(enabled).
int lua_engine_debugger_enable(lua_State *state) noexcept;
/// Lua binding: Lua engine.debugger_add_breakpoint(file, line).
int lua_engine_debugger_add_breakpoint(lua_State *state) noexcept;
/// Lua binding: Lua engine.debugger_clear_breakpoints().
int lua_engine_debugger_clear_breakpoints(lua_State *state) noexcept;
/// Lua binding: Lua engine.debugger_add_watch(expr).
int lua_engine_debugger_add_watch(lua_State *state) noexcept;
/// Lua binding: Lua engine.debugger_clear_watches().
int lua_engine_debugger_clear_watches(lua_State *state) noexcept;
/// Lua binding: Lua engine.debugger_last_breakpoint().
int lua_engine_debugger_last_breakpoint(lua_State *state) noexcept;
/// Lua binding: Lua engine.debugger_last_callstack().
int lua_engine_debugger_last_callstack(lua_State *state) noexcept;
/// Lua binding: Lua engine.debugger_last_watch_values().
int lua_engine_debugger_last_watch_values(lua_State *state) noexcept;

/// Sets the Lua state that owns debugger/profiler hooks.
void set_debug_lua_state(lua_State *state) noexcept;
/// Refreshes debugger/profiler/sandbox hooks on the owning Lua state.
void refresh_debug_lua_hook() noexcept;
/// Arms hooks for an engine-side dispatch boundary; the shared per-frame
/// instruction budget is NOT reset here.
void arm_debug_lua_hook(lua_State *state) noexcept;
/// True once this frame's shared instruction budget is exhausted.
bool debug_instruction_budget_exhausted() noexcept;
/// True when this frame's budget is already spent, so a dispatch must not
/// start: it would fail at its first instruction through no fault of its
/// own. The first skip in a frame logs one Warning naming `context`.
bool skip_dispatch_for_spent_budget(const char *context) noexcept;
/// Refills the shared per-frame instruction budget; called when the
/// published clock's frame index changes and on limit/sandbox
/// reconfiguration.
void refill_debug_instruction_budget() noexcept;
/// Applies the current hook configuration to an explicit Lua thread; hooks
/// are per-thread in Lua 5.4, so coroutines must arm them before resuming.
void apply_debug_lua_hook(lua_State *state) noexcept;
/// Runs `chunk` (Lua source) as a debugger evaluation and leaves exactly
/// one value on `state`'s stack: the chunk's first result on LUA_OK,
/// otherwise the error message (a null `chunk` included, so callers pop
/// one value on every status). A null `state` is the one exception: it
/// returns LUA_ERRRUN with no stack to push on. The chunk runs on a fresh
/// Lua thread that
/// carries only an instruction-budget hook, for two reasons: Lua never
/// calls hooks on a thread that is already inside a hook (which is where a
/// paused script's debugger evaluates), so a budget on the paused thread
/// could not fire; and a thread without the debugger's line/call hooks
/// cannot re-enter the breakpoint machinery. A nonterminating expression
/// therefore ends in a bounded error instead of holding the main thread,
/// and the paused thread's own hooks are never touched.
int run_bounded_debug_chunk(lua_State *state, const char *chunk) noexcept;
/// Clears transient debugger/profiler state.
void reset_debug_bindings() noexcept;

/// Clears all registered debugger breakpoints.
void debugger_clear_breakpoints() noexcept;
/// Clears only the breakpoints registered for one source file, matching the
/// DAP setBreakpoints per-source replace contract.
void debugger_clear_breakpoints_for_source(const char *file) noexcept;
/// Adds a breakpoint on `line`, counted from 1, of the script `file` names:
/// by the end of its path in the project, or by its whole path on disk.
/// False when the table is full, or `file` is empty or too long to hold.
bool debugger_add_breakpoint(const char *file, int line) noexcept;

/// Updates the sandbox-enabled flag used by the debug hook.
void set_debug_sandbox_enabled(bool enabled) noexcept;
/// Returns the sandbox-enabled flag used by the debug hook.
bool debug_sandbox_enabled() noexcept;
/// Updates the instruction limit used by the debug hook.
void set_debug_instruction_limit(int limit) noexcept;
/// Returns the instruction limit used by the debug hook.
int debug_instruction_limit() noexcept;

} // namespace engine::scripting
