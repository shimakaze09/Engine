// Builds the service namespaces declared in service_namespaces.h from one
// row table. Each member is the engine.* function itself, looked up once
// when the VM is built, so the two names are one function and cannot
// drift apart.

#include "service_namespaces.h"

#include <cstdio>
#include <cstring>
#include <iterator>

#include "engine/core/logging.h"

namespace engine::scripting {

namespace {

// Grouped by namespace, each group's rows together: registration makes a
// table when the namespace changes from one row to the next.
constexpr ServiceMember kServiceMembers[] = {
    // World queries and settings, as Unity's Physics class holds them;
    // a body's or collider's own settings stay with its entity.
    {"Physics", "raycast", "raycast"},
    {"Physics", "raycast_all", "raycast_all"},
    {"Physics", "overlap_sphere", "overlap_sphere"},
    {"Physics", "overlap_box", "overlap_box"},
    {"Physics", "sweep_sphere", "sweep_sphere"},
    {"Physics", "sweep_box", "sweep_box"},
    {"Physics", "sweep_capsule", "sweep_capsule"},
    {"Physics", "set_gravity", "set_gravity"},
    {"Physics", "get_gravity", "get_gravity"},
    {"Physics", "layer_mask", "layer_mask"},
    {"Physics", "layer_bit", "layer_bit"},
    {"Physics", "layer_name", "layer_name"},
    {"Physics", "create_material", "create_physics_material"},
    // Sounds and music; an entity's Audio Source stays with its entity.
    {"Audio", "load", "load_sound"},
    {"Audio", "unload", "unload_sound"},
    {"Audio", "play", "play_sound"},
    {"Audio", "play_at", "play_sound_at"},
    {"Audio", "stop", "stop_sound"},
    {"Audio", "stop_all", "stop_all_sounds"},
    {"Audio", "set_master_volume", "set_master_volume"},
    {"Audio", "set_bus_volume", "set_bus_volume"},
    {"Audio", "play_music", "play_music"},
    {"Audio", "stop_music", "stop_music"},
    // The scene as a whole, as Unity's SceneManager and GameObject.Find.
    {"Scene", "load", "load_scene"},
    {"Scene", "save", "save_scene"},
    {"Scene", "new", "new_scene"},
    {"Scene", "instantiate", "instantiate"},
    {"Scene", "save_prefab", "save_prefab"},
    {"Scene", "find", "find_entity_by_name"},
    {"Scene", "find_by_tag", "find_entities_by_tag"},
    {"Scene", "entity_count", "get_entity_count"},
    // Keys, actions, axes and gamepads, as Unity's Input class.
    {"Input", "is_key_down", "is_key_down"},
    {"Input", "is_key_pressed", "is_key_pressed"},
    {"Input", "is_key_released", "is_key_released"},
    {"Input", "set_cursor_mode", "set_cursor_mode"},
    {"Input", "cursor_mode", "cursor_mode"},
    {"Input", "register_action", "register_action"},
    {"Input", "register_axis", "register_axis"},
    {"Input", "is_action_down", "is_action_down"},
    {"Input", "is_action_pressed", "is_action_pressed"},
    {"Input", "is_action_released", "is_action_released"},
    {"Input", "action_value", "action_value"},
    {"Input", "axis_value", "axis_value"},
    {"Input", "is_gamepad_connected", "is_gamepad_connected"},
    {"Input", "gamepad_count", "gamepad_count"},
    {"Input", "is_gamepad_button_down", "is_gamepad_button_down"},
    {"Input", "gamepad_axis_value", "gamepad_axis_value"},
    {"Input", "add_action", "add_input_action"},
    {"Input", "add_axis", "add_input_axis"},
    {"Input", "is_mapped_action_down", "is_mapped_action_down"},
    {"Input", "is_mapped_action_pressed", "is_mapped_action_pressed"},
    {"Input", "mapped_axis_value", "mapped_axis_value"},
    {"Input", "rebind_action", "rebind_action"},
    {"Input", "save_config", "save_input_config"},
    {"Input", "load_config", "load_input_config"},
    // The simulation clock, as Unity's Time.
    {"Time", "delta", "delta_time"},
    {"Time", "elapsed", "elapsed_time"},
    {"Time", "frame_count", "frame_count"},
    // The engine's seeded stream, as Unity's Random.
    {"Random", "value", "random"},
    {"Random", "int", "random_int"},
    {"Random", "set_seed", "set_seed"},
    {"Debug", "log", "log"},
    {"Navigation", "find_path", "find_path"},
    {"Assets", "load_async", "load_asset_async"},
    {"Assets", "is_ready", "is_asset_ready"},
};

/// Logs a row whose engine function is missing: a defect in the table.
void report_missing(const ServiceMember &row) noexcept {
  char message[160] = {};
  std::snprintf(message, sizeof(message),
                "%s.%s names engine.%s, which is not a function; skipped",
                row.space, row.name, row.engineName);
  core::log_message(core::LogLevel::Error, "scripting", message);
}

} // namespace

const ServiceMember *service_members(std::size_t *count) noexcept {
  if (count != nullptr) {
    *count = std::size(kServiceMembers);
  }
  return kServiceMembers;
}

void register_service_namespaces(lua_State *state) noexcept {
  lua_getglobal(state, "engine");
  const int engineIndex = lua_absindex(state, -1);
  const char *space = nullptr;
  for (const ServiceMember &row : kServiceMembers) {
    if ((space == nullptr) || (std::strcmp(space, row.space) != 0)) {
      if (space != nullptr) {
        lua_setglobal(state, space);
      }
      space = row.space;
      lua_newtable(state);
    }
    lua_getfield(state, engineIndex, row.engineName);
    if (lua_isfunction(state, -1) == 0) {
      lua_pop(state, 1);
      report_missing(row);
      continue;
    }
    lua_setfield(state, -2, row.name);
  }
  if (space != nullptr) {
    lua_setglobal(state, space);
  }
  lua_pop(state, 1);
}

} // namespace engine::scripting
