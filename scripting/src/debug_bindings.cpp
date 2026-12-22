// Implements private Lua profiler, debugger, and hook-state bindings.

#include "debug_bindings.h"

#include "debug_stop_handler.h"
#include "engine/core/logging.h"
#include "engine/core/string_util.h"
#include "engine/scripting/script_limits.h"
#include "script_chunk.h"
#include "script_namespaces.h"

extern "C" {
#include "lauxlib.h"
#include "lua.h"
}

#include <cstddef>
#include <cstdint>
#include <cstdio>
#include <cstring>

namespace engine::scripting {
namespace {

constexpr std::size_t kMaxProfilerEntries = 256U;

/// Stores profiler sample counts by Lua function name.
struct ProfilerEntry final {
  char name[96] = {};
  std::uint32_t samples = 0U;
  bool occupied = false;
};

constexpr std::size_t kMaxBreakpoints = 64U;

/// One breakpoint. `file` is as its setter names it: a script gives the
/// end of a script's path, an editor the script's whole path on disk.
struct DebugBreakpoint final {
  char file[kMaxScriptOsPath] = {};
  int line = 0;
  bool active = false;
};

constexpr std::size_t kMaxDebugWatches = 32U;
constexpr int kInstructionQuantum = 1000;

lua_State *g_hookState = nullptr;
ProfilerEntry g_profilerEntries[kMaxProfilerEntries]{};
bool g_profilerEnabled = false;
DebugBreakpoint g_breakpoints[kMaxBreakpoints]{};
char g_watchExprs[kMaxDebugWatches][96]{};
std::size_t g_watchCount = 0U;
char g_lastWatchOutput[1024] = {};
char g_lastCallstack[2048] = {};
char g_lastBreakpointFile[160] = {};
int g_lastBreakpointLine = 0;
std::uint32_t g_breakpointHitCount = 0U;
bool g_debuggerEnabled = false;
DebugStepMode g_dapStepMode = DebugStepMode::Continue;
/// The debugger front end stops go to (set_debug_stop_handler).
DebugStopHandler g_stopHandler{};
int g_dapStepDepth = 0;
bool g_sandboxEnabled = true;
int g_instructionLimit = kDefaultInstructionLimit;
std::int64_t g_frameBudgetRemaining = kDefaultInstructionLimit;
bool g_instructionBudgetExhausted = false;
// Whether this frame already reported that its spent budget skipped a
// dispatch; one line a frame, not one per skipped script.
bool g_budgetSkipReported = false;
/// Instructions the current debugger evaluation may still spend. Separate
/// from the frame budget: an evaluation is debugger work performed while
/// the frame is paused, so it neither draws on nor is limited by what the
/// paused frame has left.
std::int64_t g_evaluationBudgetRemaining = 0;

/// Instruction budget for one debugger evaluation: the configured sandbox
/// limit, or the default limit when the sandbox limit is disabled, because
/// a debugger evaluation is never a legitimate place for unbounded work.
int evaluation_budget() noexcept {
  return (g_instructionLimit > 0) ? g_instructionLimit
                                  : kDefaultInstructionLimit;
}

/// Count hook of a debugger-evaluation thread: charges the evaluation
/// budget and raises once it is spent. It is the only hook that thread
/// carries, so nothing here can reach the breakpoint machinery.
void evaluation_budget_hook(lua_State *thread, lua_Debug *ar) noexcept {
  if ((thread == nullptr) || (ar == nullptr) || (ar->event != LUA_HOOKCOUNT)) {
    return;
  }
  g_evaluationBudgetRemaining -= kInstructionQuantum;
  if (g_evaluationBudgetRemaining <= 0) {
    g_evaluationBudgetRemaining = 0;
    // luaL_error formats through lua_pushfstring, whose directives are
    // limited to %d for integers; the budget is an int for that reason.
    luaL_error(thread,
               "debugger evaluation exceeded its instruction budget (%d "
               "instructions)",
               evaluation_budget());
  }
}

/// Records one profiler sample for the requested function name.
void profiler_record_sample(const char *name) noexcept {
  if ((name == nullptr) || (name[0] == '\0')) {
    name = "<anonymous>";
  }

  for (std::size_t i = 0U; i < kMaxProfilerEntries; ++i) {
    if (!g_profilerEntries[i].occupied) {
      continue;
    }
    if (std::strcmp(g_profilerEntries[i].name, name) == 0) {
      ++g_profilerEntries[i].samples;
      return;
    }
  }

  for (std::size_t i = 0U; i < kMaxProfilerEntries; ++i) {
    if (g_profilerEntries[i].occupied) {
      continue;
    }
    std::snprintf(g_profilerEntries[i].name, sizeof(g_profilerEntries[i].name),
                  "%s", name);
    g_profilerEntries[i].samples = 1U;
    g_profilerEntries[i].occupied = true;
    return;
  }
}

/// Whether a breakpoint set on `file` stands in the script at `path`.
bool breakpoint_in_script(const char *file, const char *path) noexcept {
  const std::size_t pathLength = std::strlen(path);
  const std::size_t fileLength = std::strlen(file);
  return ((pathLength >= fileLength) &&
          (std::strcmp(path + (pathLength - fileLength), file) == 0)) ||
         script_is_file(path, file);
}

/// Returns whether a source/line location matches a registered breakpoint.
bool debugger_line_matches(const char *source, int line) noexcept {
  if ((source == nullptr) || (line <= 0)) {
    return false;
  }

  const char *normalizedSource = source;
  if (normalizedSource[0] == '@') {
    ++normalizedSource;
  }

  for (std::size_t i = 0U; i < kMaxBreakpoints; ++i) {
    if (!g_breakpoints[i].active || (g_breakpoints[i].line != line)) {
      continue;
    }
    if (breakpoint_in_script(g_breakpoints[i].file, normalizedSource)) {
      return true;
    }
  }
  return false;
}

/// Captures configured debugger watch expression values.
void debugger_capture_watch_values(lua_State *state) noexcept {
  g_lastWatchOutput[0] = '\0';
  if ((state == nullptr) || (g_watchCount == 0U)) {
    return;
  }

  std::size_t writeOffset = 0U;
  for (std::size_t i = 0U; i < g_watchCount; ++i) {
    const char *expr = g_watchExprs[i];
    char chunk[160] = {};
    constexpr const char kWatchPrefix[] = "return (";
    constexpr std::size_t kWatchPrefixLength = sizeof(kWatchPrefix) - 1U;
    std::memcpy(chunk, kWatchPrefix, kWatchPrefixLength);
    std::size_t exprLength = 0U;
    while ((exprLength < (sizeof(g_watchExprs[0]) - 1U)) &&
           (expr[exprLength] != '\0')) {
      ++exprLength;
    }
    std::memcpy(chunk + kWatchPrefixLength, expr, exprLength);
    chunk[kWatchPrefixLength + exprLength] = ')';
    chunk[kWatchPrefixLength + exprLength + 1U] = '\0';

    const int callStatus = run_bounded_debug_chunk(state, chunk);
    if (callStatus == LUA_ERRSYNTAX) {
      lua_pop(state, 1);
      continue;
    }

    const char *value = "<error>";
    char valueBuffer[128] = {};
    if (callStatus == LUA_OK) {
      if (lua_isnumber(state, -1) != 0) {
        std::snprintf(valueBuffer, sizeof(valueBuffer), "%g",
                      static_cast<double>(lua_tonumber(state, -1)));
        value = valueBuffer;
      } else if (lua_isboolean(state, -1) != 0) {
        value = (lua_toboolean(state, -1) != 0) ? "true" : "false";
      } else if (lua_isstring(state, -1) != 0) {
        value = lua_tostring(state, -1);
      } else if (lua_isnil(state, -1) != 0) {
        value = "nil";
      } else {
        value = luaL_typename(state, -1);
      }
      lua_pop(state, 1);
    } else {
      lua_pop(state, 1);
    }

    if (writeOffset < (sizeof(g_lastWatchOutput) - 1U)) {
      const int written =
          std::snprintf(g_lastWatchOutput + writeOffset,
                        sizeof(g_lastWatchOutput) - writeOffset, "%s%s=%s",
                        (writeOffset == 0U) ? "" : "; ", expr, value);
      if (written > 0) {
        const std::size_t delta = static_cast<std::size_t>(written);
        writeOffset = (writeOffset + delta < sizeof(g_lastWatchOutput))
                          ? (writeOffset + delta)
                          : (sizeof(g_lastWatchOutput) - 1U);
      }
    }
  }
}

/// The number of active call frames on `state`'s stack.
int lua_stack_depth(lua_State *state) noexcept {
  lua_Debug frame{};
  int depth = 0;
  while (lua_getstack(state, depth, &frame) != 0) {
    ++depth;
  }
  return depth;
}

/// Whether a debugger front end is installed and has a client to stop for.
bool stop_handler_listening() noexcept {
  return (g_stopHandler.active != nullptr) &&
         (g_stopHandler.onStopped != nullptr) && g_stopHandler.active();
}

/// Handles the Lua debug/profiler/sandbox hook callback.
void scripting_debug_hook(lua_State *state, lua_Debug *ar) noexcept {
  if ((state == nullptr) || (ar == nullptr)) {
    return;
  }

  if (g_sandboxEnabled && ar->event == LUA_HOOKCOUNT) {
    g_frameBudgetRemaining -= kInstructionQuantum;
    if (g_frameBudgetRemaining <= 0) {
      g_frameBudgetRemaining = 0;
      if (!g_instructionBudgetExhausted) {
        g_instructionBudgetExhausted = true;
        apply_debug_lua_hook(state);
        if (g_hookState != state) {
          apply_debug_lua_hook(g_hookState);
        }
      }
      luaL_error(state,
                 "CPU instruction limit exceeded (%d instructions per frame)",
                 g_instructionLimit);
    }
    return;
  }

  if (g_profilerEnabled && (ar->event == LUA_HOOKCALL)) {
    if (lua_getinfo(state, "n", ar) != 0) {
      profiler_record_sample((ar->name != nullptr) ? ar->name : "<anonymous>");
    }
  }

  if (!g_debuggerEnabled) {
    return;
  }

  if ((g_dapStepMode == DebugStepMode::StepOut) && (ar->event == LUA_HOOKRET)) {
    if ((lua_stack_depth(state) - 1) <= g_dapStepDepth) {
      g_dapStepMode = DebugStepMode::StepIn;
    }
    return;
  }

  if (ar->event != LUA_HOOKLINE) {
    return;
  }

  if (lua_getinfo(state, "Sln", ar) == 0) {
    return;
  }

  bool shouldStop = false;
  const char *reason = "breakpoint";

  if (debugger_line_matches(ar->source, ar->currentline)) {
    shouldStop = true;
    reason = "breakpoint";
  } else if (g_dapStepMode == DebugStepMode::StepIn) {
    shouldStop = true;
    reason = "step";
  } else if (g_dapStepMode == DebugStepMode::Next) {
    if (lua_stack_depth(state) <= g_dapStepDepth) {
      shouldStop = true;
      reason = "step";
    }
  }

  if (!shouldStop) {
    return;
  }

  const char *source = (ar->source != nullptr) ? ar->source : "";
  if (source[0] == '@') {
    ++source;
  }
  std::snprintf(g_lastBreakpointFile, sizeof(g_lastBreakpointFile), "%s",
                source);
  g_lastBreakpointLine = ar->currentline;
  ++g_breakpointHitCount;

  luaL_traceback(state, state, "breakpoint", 1);
  const char *trace = lua_tostring(state, -1);
  if (trace != nullptr) {
    std::snprintf(g_lastCallstack, sizeof(g_lastCallstack), "%s", trace);
  }
  lua_pop(state, 1);
  debugger_capture_watch_values(state);

  if (stop_handler_listening()) {
    const int currentDepth = lua_stack_depth(state);
    g_dapStepMode =
        g_stopHandler.onStopped(state, source, ar->currentline, reason);
    g_dapStepDepth = currentDepth;
    refresh_debug_lua_hook();
  }
}

} // namespace

void set_debug_stop_handler(const DebugStopHandler &handler) noexcept {
  g_stopHandler = handler;
}

int lua_engine_profiler_enable(lua_State *state) noexcept {
  g_profilerEnabled =
      (lua_gettop(state) >= 1) && (lua_toboolean(state, 1) != 0);
  refresh_debug_lua_hook();
  lua_pushboolean(state, 1);
  return 1;
}

int lua_engine_profiler_reset(lua_State *state) noexcept {
  static_cast<void>(state);
  for (std::size_t i = 0U; i < kMaxProfilerEntries; ++i) {
    g_profilerEntries[i] = ProfilerEntry{};
  }
  return 0;
}

int lua_engine_profiler_get_count(lua_State *state) noexcept {
  const char *name = lua_tostring(state, 1);
  if (name == nullptr) {
    lua_pushinteger(state, 0);
    return 1;
  }

  for (std::size_t i = 0U; i < kMaxProfilerEntries; ++i) {
    if (!g_profilerEntries[i].occupied) {
      continue;
    }
    if (std::strcmp(g_profilerEntries[i].name, name) == 0) {
      lua_pushinteger(state,
                      static_cast<lua_Integer>(g_profilerEntries[i].samples));
      return 1;
    }
  }

  lua_pushinteger(state, 0);
  return 1;
}

int lua_engine_debugger_enable(lua_State *state) noexcept {
  g_debuggerEnabled =
      (lua_gettop(state) >= 1) && (lua_toboolean(state, 1) != 0);
  refresh_debug_lua_hook();
  lua_pushboolean(state, 1);
  return 1;
}

int lua_engine_debugger_add_breakpoint(lua_State *state) noexcept {
  const char *file = lua_tostring(state, 1);
  if ((file == nullptr) || (lua_isnumber(state, 2) == 0)) {
    lua_pushboolean(state, 0);
    return 1;
  }
  const int line = static_cast<int>(lua_tointeger(state, 2));
  lua_pushboolean(state, debugger_add_breakpoint(file, line) ? 1 : 0);
  return 1;
}

int lua_engine_debugger_clear_breakpoints(lua_State *state) noexcept {
  static_cast<void>(state);
  debugger_clear_breakpoints();
  lua_pushboolean(state, 1);
  return 1;
}

int lua_engine_debugger_add_watch(lua_State *state) noexcept {
  const char *expr = lua_tostring(state, 1);
  if ((expr == nullptr) || (g_watchCount >= kMaxDebugWatches)) {
    lua_pushboolean(state, 0);
    return 1;
  }
  // A cut expression is another one, whose value would show for this one.
  const bool held = core::copy_string_strict(g_watchExprs[g_watchCount],
                                             sizeof(g_watchExprs[0]), expr);
  if (held) {
    ++g_watchCount;
  } else {
    core::log_message(core::LogLevel::Error, "scripting",
                      "watch refused: its expression is too long");
  }
  lua_pushboolean(state, held ? 1 : 0);
  return 1;
}

int lua_engine_debugger_clear_watches(lua_State *state) noexcept {
  static_cast<void>(state);
  g_watchCount = 0U;
  g_lastWatchOutput[0] = '\0';
  return 0;
}

int lua_engine_debugger_last_breakpoint(lua_State *state) noexcept {
  if (g_lastBreakpointLine <= 0) {
    lua_pushnil(state);
    return 1;
  }
  lua_newtable(state);
  lua_pushstring(state, g_lastBreakpointFile);
  lua_setfield(state, -2, "file");
  lua_pushinteger(state, static_cast<lua_Integer>(g_lastBreakpointLine));
  lua_setfield(state, -2, "line");
  lua_pushinteger(state, static_cast<lua_Integer>(g_breakpointHitCount));
  lua_setfield(state, -2, "hits");
  return 1;
}

int lua_engine_debugger_last_callstack(lua_State *state) noexcept {
  lua_pushstring(state, g_lastCallstack);
  return 1;
}

int lua_engine_debugger_last_watch_values(lua_State *state) noexcept {
  lua_pushstring(state, g_lastWatchOutput);
  return 1;
}

void set_debug_lua_state(lua_State *state) noexcept { g_hookState = state; }

void apply_debug_lua_hook(lua_State *state) noexcept {
  if (state == nullptr) {
    return;
  }

  int mask = 0;
  int count = 0;
  if (g_profilerEnabled) {
    mask |= LUA_MASKCALL;
  }
  if (g_debuggerEnabled) {
    mask |= LUA_MASKLINE;
    if (g_dapStepMode != DebugStepMode::Continue) {
      mask |= LUA_MASKCALL | LUA_MASKRET;
    }
  }
  if (g_sandboxEnabled && g_instructionLimit > 0) {
    mask |= LUA_MASKCOUNT;
    count = g_instructionBudgetExhausted ? 1 : kInstructionQuantum;
  }

  if (mask == 0) {
    lua_sethook(state, nullptr, 0, 0);
    return;
  }

  lua_sethook(state, &scripting_debug_hook, mask, count);
}

void refresh_debug_lua_hook() noexcept { apply_debug_lua_hook(g_hookState); }

namespace {

/// Protected on the evaluation thread: pushes the console namespace,
/// which may be made here.
int console_namespace_trampoline(lua_State *thread) noexcept {
  push_console_namespace(thread);
  return 1;
}

/// Gives the chunk on top of `thread` its namespace: what the paused
/// script sees, so an expression reads its names; with no script running,
/// the console's one namespace. The status of making that namespace.
int give_evaluation_namespace(lua_State *state, lua_State *thread) noexcept {
  if (push_running_namespace(state, 0)) {
    lua_xmove(state, thread, 1);
  } else {
    lua_pushcfunction(thread, &console_namespace_trampoline);
    const int status = lua_pcall(thread, 0, 1, 0);
    if (status != LUA_OK) {
      lua_remove(thread, -2);
      return status;
    }
  }
  static_cast<void>(set_function_namespace(thread, -2));
  return LUA_OK;
}

} // namespace

int run_bounded_debug_chunk(lua_State *state, const char *chunk) noexcept {
  if (state == nullptr) {
    return LUA_ERRRUN;
  }
  if (chunk == nullptr) {
    // Same shape as every other failure: the caller pops exactly one
    // value whatever the status, so the refusal is the error message.
    lua_pushliteral(state, "invalid debugger evaluation");
    return LUA_ERRRUN;
  }
  // The thread is anchored by the slot lua_newthread pushes on `state`
  // for as long as the evaluation runs; once its one result has been
  // moved across, that slot is dropped and the thread is collectable.
  lua_State *thread = lua_newthread(state);
  lua_sethook(thread, &evaluation_budget_hook, LUA_MASKCOUNT,
              kInstructionQuantum);
  g_evaluationBudgetRemaining = evaluation_budget();

  int status = luaL_loadstring(thread, chunk);
  if (status == LUA_OK) {
    status = give_evaluation_namespace(state, thread);
  }
  if (status == LUA_OK) {
    status = lua_pcall(thread, 0, 1, 0);
  }
  lua_xmove(thread, state, 1);
  lua_remove(state, -2);
  return status;
}

void arm_debug_lua_hook(lua_State *state) noexcept {
  apply_debug_lua_hook(state);
}

bool debug_instruction_budget_exhausted() noexcept {
  return g_instructionBudgetExhausted;
}

bool skip_dispatch_for_spent_budget(const char *context) noexcept {
  if (!g_instructionBudgetExhausted) {
    return false;
  }
  if (!g_budgetSkipReported) {
    g_budgetSkipReported = true;
    char message[256] = {};
    std::snprintf(message, sizeof(message),
                  "the frame's Lua instruction budget is spent: later script "
                  "hooks this frame are skipped and run again next frame "
                  "(first skipped: %s)",
                  (context != nullptr) ? context : "");
    core::log_message(core::LogLevel::Warning, "scripting", message);
  }
  return true;
}

void refill_debug_instruction_budget() noexcept {
  g_frameBudgetRemaining = g_instructionLimit;
  g_instructionBudgetExhausted = false;
  g_budgetSkipReported = false;
  refresh_debug_lua_hook();
}

void reset_debug_bindings() noexcept {
  for (std::size_t i = 0U; i < kMaxProfilerEntries; ++i) {
    g_profilerEntries[i] = ProfilerEntry{};
  }
  debugger_clear_breakpoints();
  g_watchCount = 0U;
  g_lastWatchOutput[0] = '\0';
  g_lastCallstack[0] = '\0';
  g_lastBreakpointFile[0] = '\0';
  g_lastBreakpointLine = 0;
  g_breakpointHitCount = 0U;
  g_profilerEnabled = false;
  g_debuggerEnabled = false;
  g_dapStepMode = DebugStepMode::Continue;
  g_dapStepDepth = 0;
  g_frameBudgetRemaining = g_instructionLimit;
  g_instructionBudgetExhausted = false;
  g_budgetSkipReported = false;
}

void debugger_clear_breakpoints() noexcept {
  for (std::size_t i = 0U; i < kMaxBreakpoints; ++i) {
    g_breakpoints[i] = DebugBreakpoint{};
  }
}

void debugger_clear_breakpoints_for_source(const char *file) noexcept {
  if (file == nullptr) {
    return;
  }

  for (std::size_t i = 0U; i < kMaxBreakpoints; ++i) {
    if (g_breakpoints[i].active &&
        (std::strcmp(g_breakpoints[i].file, file) == 0)) {
      g_breakpoints[i] = DebugBreakpoint{};
    }
  }
}

bool debugger_add_breakpoint(const char *file, int line) noexcept {
  if ((file == nullptr) || (file[0] == '\0') || (line <= 0)) {
    return false;
  }
  for (std::size_t i = 0U; i < kMaxBreakpoints; ++i) {
    if (g_breakpoints[i].active) {
      continue;
    }
    if (!core::copy_string_strict(g_breakpoints[i].file,
                                  sizeof(g_breakpoints[i].file), file)) {
      core::log_message(core::LogLevel::Error, "scripting",
                        "breakpoint refused: its file's path is too long");
      return false;
    }
    g_breakpoints[i].line = line;
    g_breakpoints[i].active = true;
    return true;
  }
  return false;
}

void set_debug_sandbox_enabled(bool enabled) noexcept {
  const bool wasEnabled = g_sandboxEnabled;
  g_sandboxEnabled = enabled;
  if (enabled && !wasEnabled) {
    refill_debug_instruction_budget();
  }
}

bool debug_sandbox_enabled() noexcept { return g_sandboxEnabled; }

void set_debug_instruction_limit(int limit) noexcept {
  g_instructionLimit = limit;
  refill_debug_instruction_budget();
}

int debug_instruction_limit() noexcept { return g_instructionLimit; }

} // namespace engine::scripting
