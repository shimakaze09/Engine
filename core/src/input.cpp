// The input system: starts and stops device state, the action mapper and
// touch together, carries each platform event and frame through all three
// in that order, and keeps the scripts' action and axis shorthand over the
// mapper.

#include "engine/core/input.h"

#include <cstddef>
#include <cstdint>
#include <cstdio>

#include "engine/core/input_map.h"
#include "engine/core/logging.h"
#include "engine/core/platform_event.h"
#include "engine/core/project_data.h"
#include "engine/core/touch_input.h"
#include "input_frame.h"
#include "input_state_lifecycle.h"

namespace engine::core {

namespace {

bool g_inputInitialized = false;

} // namespace

/// Initializes the owning system for input. The named project's persisted
/// per-user rebindings are restored here when the file exists, and take
/// precedence over script defaults registered later.
bool initialize_input() noexcept {
  if (g_inputInitialized) {
    return true;
  }

  input_state_reset();
  g_inputInitialized = true;

  static_cast<void>(initialize_input_mapper());
  static_cast<void>(initialize_touch_input());
  set_touch_mouse_sink(&input_process_event);

  // Saved bindings belong to a project; a core with none named (a tool,
  // a test) starts from the registered defaults.
  char bindingsPath[1024] = {};
  if (project_data_named() &&
      input_bindings_default_path(bindingsPath, sizeof(bindingsPath))) {
    FILE *probe = nullptr;
#ifdef _WIN32
    if ((fopen_s(&probe, bindingsPath, "rb") == 0) && (probe != nullptr)) {
#else
    probe = std::fopen(bindingsPath, "rb");
    if (probe != nullptr) {
#endif
      std::fclose(probe);
      if (load_input_bindings(bindingsPath)) {
        log_message(LogLevel::Info, "input", "loaded saved input bindings");
      }
    }
  }
  return true;
}

/// Clears run-scoped gameplay registrations; device state and the
/// persisted input map stay untouched.
void clear_gameplay_bindings() noexcept {
  clear_unpersisted_input_mappings();
  clear_action_callbacks();
  clear_touch_callbacks();
}

/// Live script-registered actions (teardown-regression introspection).
std::size_t gameplay_action_count() noexcept {
  return unpersisted_input_action_count();
}

/// Live script-registered axes (teardown-regression introspection).
std::size_t gameplay_axis_count() noexcept {
  return unpersisted_input_axis_count();
}

void shutdown_input() noexcept {
  input_log_shutdown();
  set_touch_mouse_sink(nullptr);
  shutdown_touch_input();
  shutdown_input_mapper();
  g_inputInitialized = false;
  input_state_reset();
}

void begin_input_frame() noexcept {
  input_state_begin_frame();
  input_mapper_begin_frame();
  touch_begin_frame();
}

void input_process_event(const PlatformEvent &event) noexcept {
  input_state_process_event(event);
  input_mapper_process_event(event);
  touch_process_event(event);
}

/// Ends the frame for the mapper and touch before device state closes the
/// steps' time window; key and mouse state is kept per event and needs no
/// end-of-frame sync.
void end_input_frame() noexcept {
  input_mapper_end_frame();
  touch_end_frame();
  input_state_end_frame();
}

// The legacy action and axis calls are a thin layer over the input
// mapper, so there is one registry: an action a script registers here is
// the one add_input_action, rebinding and the bindings document see, and a
// persisted binding outranks a script default either way.

bool register_action(const char *name, KeyScancode key,
                     int mouseButton) noexcept {
  InputBinding bindings[2] = {};
  std::uint32_t count = 0U;
  if (key >= 0) {
    bindings[count].type = InputBindingType::Key;
    bindings[count].code = key;
    ++count;
  }
  if (mouseButton >= 0) {
    bindings[count].type = InputBindingType::MouseButton;
    bindings[count].code = mouseButton;
    ++count;
  }
  return add_input_action(name, bindings, count);
}

bool is_action_down(const char *name) noexcept {
  return is_mapped_action_down(name);
}

bool is_action_pressed(const char *name) noexcept {
  return is_mapped_action_pressed(name);
}

float action_value(const char *name) noexcept {
  return is_mapped_action_down(name) ? 1.0F : 0.0F;
}

bool register_axis(const char *name, KeyScancode negativeKey,
                   KeyScancode positiveKey) noexcept {
  InputAxisSource source{};
  source.type = AxisSourceType::KeyPair;
  source.negativeKey = negativeKey;
  source.positiveKey = positiveKey;
  return add_input_axis(name, &source, 1U);
}

float axis_value(const char *name) noexcept {
  return mapped_axis_value(name);
}

} // namespace engine::core
