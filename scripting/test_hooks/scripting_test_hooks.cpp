// Implements the scripting test hooks that need the module's private
// helpers and no component's own state: running a script file, calling a
// function by name and the writable copy of the engine table. A hook that
// reads what a component keeps to itself is defined beside it.

#include "scripting_test_hooks.h"

#include "binding_util.h"
#include "debug_bindings.h"
#include "lua_state.h"
#include "script_namespaces.h"

extern "C" {
#include "lua.h"
}

#include "engine/core/logging.h"
#include "engine/core/thread_affinity.h"

namespace engine::scripting {
namespace {

void log_refusal(const char *reason) noexcept {
  core::log_message(core::LogLevel::Error, "scripting", reason);
}

/// One call by name on its way through the protected trampoline.
struct GlobalCall final {
  const char *name = nullptr;
  /// The one argument, or null for none.
  const float *arg = nullptr;
  bool found = false;
};

/// Inside the protected call, because finding the name may run a
/// metamethod and pushing it may allocate.
int global_call_trampoline(lua_State *state) noexcept {
  auto *call = static_cast<GlobalCall *>(lua_touserdata(state, 1));
  push_host_global(state, call->name);
  if (lua_isfunction(state, -1) == 0) {
    return 0;
  }
  call->found = true;
  if (call->arg != nullptr) {
    lua_pushnumber(state, static_cast<lua_Number>(*call->arg));
  }
  lua_call(state, (call->arg != nullptr) ? 1 : 0, 0);
  return 0;
}

bool call_by_name(const char *name, const float *arg,
                  const char *context) noexcept {
  ENGINE_ASSERT_MAIN_THREAD();
  lua_State *state = current_lua_state();
  if (state == nullptr) {
    log_refusal("scripting not initialized");
    return false;
  }
  if (name == nullptr) {
    log_refusal("script function name is null");
    return false;
  }
  GlobalCall call{};
  call.name = name;
  call.arg = arg;
  return protected_engine_dispatch(state, &global_call_trampoline, &call, 0,
                                   context) &&
         call.found;
}

int writable_engine_trampoline(lua_State *state) noexcept {
  lua_getglobal(state, "engine");
  const int original = lua_absindex(state, -1);
  lua_newtable(state);
  lua_pushnil(state);
  while (lua_next(state, original) != 0) {
    lua_pushvalue(state, -2);
    lua_insert(state, -2);
    lua_rawset(state, -4);
  }
  lua_setglobal(state, "engine");
  return 0;
}

} // namespace

bool load_script(const char *path) noexcept {
  ENGINE_ASSERT_MAIN_THREAD();
  lua_State *state = current_lua_state();
  if (state == nullptr) {
    log_refusal("scripting not initialized");
    return false;
  }
  if (path == nullptr) {
    log_refusal("script path is null");
    return false;
  }
  if (!protected_load_host_chunk(state, path, "load_script")) {
    return false;
  }
  arm_debug_lua_hook(state);
  if (!traced_pcall(state, 0, 0)) {
    log_lua_error("load_script");
    return false;
  }
  if (debug_instruction_budget_exhausted()) {
    log_refusal("load_script: CPU instruction budget exhausted");
    return false;
  }
  return true;
}

bool call_script_function(const char *name) noexcept {
  return call_by_name(name, nullptr, "call_script_function");
}

bool call_script_function_float(const char *name, float arg) noexcept {
  return call_by_name(name, &arg, "call_script_function_float");
}

bool allow_engine_stubs_for_tests() noexcept {
  ENGINE_ASSERT_MAIN_THREAD();
  lua_State *state = current_lua_state();
  return (state != nullptr) &&
         protected_c_operation(state, &writable_engine_trampoline, nullptr, 0,
                               "allow_engine_stubs_for_tests");
}

} // namespace engine::scripting
