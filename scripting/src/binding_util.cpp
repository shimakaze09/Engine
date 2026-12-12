// Implements shared Lua binding helpers (argument parsing and error logging)
// for the scripting module's binding translation units.

#include "binding_util.h"

#include "debug_bindings.h"
#include "lua_math_values.h"
#include "lua_state.h"
#include "script_namespaces.h"

extern "C" {
#include "lauxlib.h"
#include "lua.h"
}

#include <cmath>
#include <cstdint>
#include <cstdio>
#include <cstring>

#include "engine/core/diagnostic.h"
#include "engine/core/logging.h"
#include "engine/core/vfs.h"

namespace engine::scripting {
namespace {

/// lua_pcall message handler: the error with the call stack appended,
/// built while the failing frames are still on the stack. A non-string
/// error is described by its __tostring, or by its type.
int traceback_message_handler(lua_State *state) noexcept {
  const char *message = lua_tostring(state, 1);
  if (message == nullptr) {
    if ((luaL_callmeta(state, 1, "__tostring") != 0) &&
        (lua_type(state, -1) == LUA_TSTRING)) {
      message = lua_tostring(state, -1);
    } else {
      message = lua_pushfstring(state, "(error object is a %s value)",
                                luaL_typename(state, 1));
    }
  }
  luaL_traceback(state, state, message, 1);
  return 1;
}

/// Protected body of push_coroutine_traceback: the coroutine arrives as
/// light userdata, and luaL_traceback's allocations stay catchable.
int coroutine_traceback_trampoline(lua_State *state) noexcept {
  auto *coroutine = static_cast<lua_State *>(lua_touserdata(state, 1));
  const char *message = lua_tostring(coroutine, -1);
  luaL_traceback(
      state, coroutine,
      (message != nullptr) ? message : "coroutine error (non-string)", 0);
  return 1;
}

/// Reads the "<chunk>:<line>:" prefix Lua's luaL_where puts on a runtime
/// or syntax error into the record's path and line. The chunk is the
/// script's path as loaded; the first colon followed by digits and another
/// colon ends it, so a drive letter ("C:/...") is never mistaken for it.
void fill_lua_where(const char *message, core::Diagnostic *record) noexcept {
  if (message == nullptr) {
    return;
  }
  for (const char *colon = std::strchr(message, ':'); colon != nullptr;
       colon = std::strchr(colon + 1, ':')) {
    const char *digits = colon + 1;
    if ((*digits < '0') || (*digits > '9')) {
      continue;
    }
    std::int32_t line = 0;
    const char *cursor = digits;
    while ((*cursor >= '0') && (*cursor <= '9') && (line < 100000000)) {
      line = (line * 10) + (*cursor - '0');
      ++cursor;
    }
    if ((*cursor != ':') || (colon == message)) {
      continue;
    }
    const std::size_t pathLength = static_cast<std::size_t>(colon - message);
    if (pathLength >= sizeof(record->path)) {
      return;
    }
    std::memcpy(record->path, message, pathLength);
    record->path[pathLength] = '\0';
    record->line = line;
    return;
  }
}

/// Carries a chunk path into the protected load trampoline, and the path
/// of the host script whose namespace it runs in, or null for a namespace
/// of its own.
struct ChunkLoadArgs final {
  const char *path = nullptr;
  const char *hostPath = nullptr;
};

/// Protected trampoline: loads the chunk file as text only, re-raising the
/// load error (syntax, I/O, memory, or a bytecode chunk) so the wrapping
/// pcall catches it, and gives the chunk its namespace. Script sources are
/// always text: Lua's undumper trusts its input, so a .lua file that
/// begins with the bytecode signature is a load error, never a chunk.
int chunk_load_trampoline(lua_State *state) noexcept {
  auto *args = static_cast<ChunkLoadArgs *>(lua_touserdata(state, 1));
  if (luaL_loadfilex(state, args->path, "t") != LUA_OK) {
    return lua_error(state);
  }
  if (args->hostPath != nullptr) {
    push_host_namespace(state, args->hostPath);
  } else {
    push_script_namespace(state);
  }
  static_cast<void>(set_function_namespace(state, -2));
  return 1;
}

bool load_chunk_in(lua_State *state, const char *path, const char *hostPath,
                   const char *context) noexcept {
  if ((state == nullptr) || (path == nullptr)) {
    return false;
  }
  char osPath[1024] = {};
  if (!resolve_script_os_path(path, osPath, sizeof(osPath))) {
    core::log_message(core::LogLevel::Error, "scripting",
                      "script path too long to resolve");
    return false;
  }
  ChunkLoadArgs args{};
  args.path = osPath;
  args.hostPath = hostPath;
  return protected_c_operation(state, &chunk_load_trampoline, &args, 1,
                               context);
}

/// Carries the created registry reference out of the ref trampoline.
struct RegistryRefArgs final {
  int ref = LUA_NOREF;
};

/// Protected trampoline: refs the value argument into the registry so a
/// registry-growth allocation failure stays catchable.
int registry_ref_trampoline(lua_State *state) noexcept {
  auto *args = static_cast<RegistryRefArgs *>(lua_touserdata(state, 1));
  args->ref = luaL_ref(state, LUA_REGISTRYINDEX);
  return 0;
}

} // namespace

/// Reads vec3 arg data. Non-finite components are rejected here so a NaN
/// or infinity from Lua fails at the call that produced it rather than
/// being logged by whichever World ingress it eventually reaches.
bool read_vec3_arg(lua_State *state, int *index, math::Vec3 *outVec) noexcept {
  if ((index == nullptr) || (outVec == nullptr)) {
    return false;
  }
  math::Vec3 value{};
  int consumed = 1;
  if (!to_vec3_value(state, *index, &value)) {
    const int first = *index;
    if (!lua_isnumber(state, first) || !lua_isnumber(state, first + 1) ||
        !lua_isnumber(state, first + 2)) {
      return false;
    }
    value = math::Vec3(static_cast<float>(lua_tonumber(state, first)),
                       static_cast<float>(lua_tonumber(state, first + 1)),
                       static_cast<float>(lua_tonumber(state, first + 2)));
    consumed = 3;
  }
  if (!std::isfinite(value.x) || !std::isfinite(value.y) ||
      !std::isfinite(value.z)) {
    return false;
  }
  *outVec = value;
  *index += consumed;
  return true;
}

bool read_optional_vec3_arg(lua_State *state, int *index,
                            const math::Vec3 &defaults,
                            math::Vec3 *outVec) noexcept {
  if ((index == nullptr) || (outVec == nullptr)) {
    return false;
  }
  math::Vec3 value{};
  if (to_vec3_value(state, *index, &value)) {
    if (!std::isfinite(value.x) || !std::isfinite(value.y) ||
        !std::isfinite(value.z)) {
      return false;
    }
    *outVec = value;
    *index += 1;
    return true;
  }
  const int first = *index;
  if (!read_optional_finite_number_arg(state, first, defaults.x, &value.x) ||
      !read_optional_finite_number_arg(state, first + 1, defaults.y,
                                       &value.y) ||
      !read_optional_finite_number_arg(state, first + 2, defaults.z,
                                       &value.z)) {
    return false;
  }
  *outVec = value;
  *index += 3;
  return true;
}

bool read_quat_arg(lua_State *state, int *index,
                   math::Quat *outQuat) noexcept {
  if ((index == nullptr) || (outQuat == nullptr)) {
    return false;
  }
  math::Quat value{};
  int consumed = 1;
  if (!to_quat_value(state, *index, &value)) {
    const int first = *index;
    for (int i = 0; i < 4; ++i) {
      if (!lua_isnumber(state, first + i)) {
        return false;
      }
    }
    value = math::Quat(static_cast<float>(lua_tonumber(state, first)),
                       static_cast<float>(lua_tonumber(state, first + 1)),
                       static_cast<float>(lua_tonumber(state, first + 2)),
                       static_cast<float>(lua_tonumber(state, first + 3)));
    consumed = 4;
  }
  if (!std::isfinite(value.x) || !std::isfinite(value.y) ||
      !std::isfinite(value.z) || !std::isfinite(value.w)) {
    return false;
  }
  *outQuat = value;
  *index += consumed;
  return true;
}

/// Reads finite number args data: the scalar counterpart of
/// read_vec3_arg, so scalar bindings reject non-finite input the same way.
bool read_finite_number_arg(lua_State *state, int index,
                            float *outValue) noexcept {
  if ((outValue == nullptr) || !lua_isnumber(state, index)) {
    return false;
  }
  const float value = static_cast<float>(lua_tonumber(state, index));
  if (!std::isfinite(value)) {
    return false;
  }
  *outValue = value;
  return true;
}

/// Reads optional finite number args data: absence is the only way to get
/// the default, so a present but invalid optional fails like a required
/// argument would instead of being silently replaced.
bool read_optional_finite_number_arg(lua_State *state, int index,
                                     float defaultValue,
                                     float *outValue) noexcept {
  if (outValue == nullptr) {
    return false;
  }
  if (lua_isnoneornil(state, index)) {
    *outValue = defaultValue;
    return true;
  }
  return read_finite_number_arg(state, index, outValue);
}

/// Copies a path or refuses over-long input so a truncated copy can never
/// silently address a different file than the caller named.
bool copy_path_strict(char *dst, std::size_t dstCapacity, const char *src,
                      const char *context) noexcept {
  if ((dst == nullptr) || (dstCapacity == 0U) || (src == nullptr)) {
    return false;
  }
  const std::size_t length = std::strlen(src);
  if (length >= dstCapacity) {
    char logBuffer[192] = {};
    std::snprintf(logBuffer, sizeof(logBuffer),
                  "%s: path length %zu exceeds the %zu-character limit; "
                  "rejected instead of truncated",
                  context, length, dstCapacity - 1U);
    core::log_message(core::LogLevel::Error, "scripting", logBuffer);
    return false;
  }
  std::memcpy(dst, src, length + 1U);
  return true;
}

/// Jails script-facing filesystem paths as defence-in-depth.
bool script_path_in_jail(const char *path, const char *context) noexcept {
  if (core::vfs_path_is_jailed(path)) {
    return true;
  }
  char logBuffer[192] = {};
  std::snprintf(logBuffer, sizeof(logBuffer),
                "%s: path refused; must be relative with forward slashes "
                "and no '..' segments",
                context);
  core::log_message(core::LogLevel::Error, "scripting", logBuffer);
  return false;
}

void log_lua_error(const char *context) noexcept {
  log_lua_error(current_lua_state(), context);
}

void log_lua_error(lua_State *state, const char *context) noexcept {
  if (state == nullptr) {
    return;
  }

  const char *message = lua_tostring(state, -1);
  if (message == nullptr) {
    message = "unknown lua error";
  }
  const char *trace = message;

  char logBuffer[1024] = {};
  if ((context != nullptr) && (context[0] != '\0')) {
    std::snprintf(logBuffer, sizeof(logBuffer), "lua error (%s): %s", context,
                  trace);
  } else {
    std::snprintf(logBuffer, sizeof(logBuffer), "lua error: %s", trace);
  }
  core::Diagnostic record =
      core::make_diagnostic(core::LogLevel::Error, "scripting", logBuffer);
  record.kind = core::FailureKind::InvariantViolated;
  fill_lua_where(message, &record);
  core::log_diagnostic(record);
  lua_pop(state, 1);
}

bool traced_pcall(lua_State *state, int nargs, int nresults) noexcept {
  const int handler = lua_gettop(state) - nargs;
  lua_pushcfunction(state, &traceback_message_handler);
  lua_insert(state, handler);
  const int status = lua_pcall(state, nargs, nresults, handler);
  lua_remove(state, handler);
  return status == LUA_OK;
}

void push_coroutine_traceback(lua_State *state, lua_State *coroutine) noexcept {
  lua_pushcfunction(state, &coroutine_traceback_trampoline);
  lua_pushlightuserdata(state, coroutine);
  if (lua_pcall(state, 1, 1, 0) != LUA_OK) {
    // The traceback could not be built (no memory): keep the bare error,
    // as the plain move did.
    lua_pop(state, 1);
    lua_xmove(coroutine, state, 1);
    return;
  }
  lua_pop(coroutine, 1);
}

bool protected_c_operation(lua_State *state, LuaDispatchFn trampoline,
                           void *args, int nresults,
                           const char *context) noexcept {
  if ((state == nullptr) || (trampoline == nullptr)) {
    return false;
  }

  lua_pushcfunction(state, trampoline);
  lua_pushlightuserdata(state, args);
  if (!traced_pcall(state, 1, nresults)) {
    log_lua_error(state, context);
    return false;
  }
  return true;
}

bool resolve_script_os_path(const char *path, char *out,
                            std::size_t outCapacity) noexcept {
  if ((path == nullptr) || (out == nullptr) || (outCapacity == 0U)) {
    return false;
  }
  if (core::vfs_resolve_os_path(path, out, outCapacity)) {
    return true;
  }
  const std::size_t length = std::strlen(path);
  if (length >= outCapacity) {
    return false;
  }
  std::memcpy(out, path, length + 1U);
  return true;
}

bool protected_load_chunk(lua_State *state, const char *path,
                          const char *context) noexcept {
  return load_chunk_in(state, path, nullptr, context);
}

bool protected_load_host_chunk(lua_State *state, const char *path,
                               const char *context) noexcept {
  return load_chunk_in(state, path, path, context);
}

bool protected_registry_ref(lua_State *state, int *outRef,
                            const char *context) noexcept {
  if (outRef != nullptr) {
    *outRef = LUA_NOREF;
  }
  if ((state == nullptr) || (outRef == nullptr) || (lua_gettop(state) < 1)) {
    return false;
  }

  RegistryRefArgs args{};
  lua_pushcfunction(state, &registry_ref_trampoline);
  lua_pushlightuserdata(state, &args);
  lua_rotate(state, -3, 2);
  if (lua_pcall(state, 2, 0, 0) != LUA_OK) {
    log_lua_error(state, context);
    return false;
  }
  *outRef = args.ref;
  return true;
}

bool protected_engine_dispatch(lua_State *state, LuaDispatchFn trampoline,
                               void *args, int nresults,
                               const char *context) noexcept {
  if ((state == nullptr) || (trampoline == nullptr)) {
    return false;
  }

  arm_debug_lua_hook(state);
  if (!protected_c_operation(state, trampoline, args, nresults, context)) {
    return false;
  }

  if (debug_instruction_budget_exhausted()) {
    lua_pop(state, nresults);
    char logBuffer[256] = {};
    std::snprintf(logBuffer, sizeof(logBuffer),
                  "lua dispatch aborted (%s): CPU instruction budget exhausted",
                  (context != nullptr) ? context : "");
    core::log_message(core::LogLevel::Error, "scripting", logBuffer);
    return false;
  }

  return true;
}

} // namespace engine::scripting
