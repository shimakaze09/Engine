// The input mapper at run time: the registry of named actions and axes,
// their bindings evaluated against the devices each frame or fixed step,
// the press and release edges and callbacks, and runtime rebinding. What
// a bindings document reads and writes lives in input_map_document.cpp.

#include "engine/core/input_map.h"
#include "engine/core/input_state.h"
#include "engine/core/logging.h"
#include "input_map_registry.h"
#include "input_steps_internal.h"

#include <array>
#include <cstring>

namespace engine::core {

namespace {

constexpr const char *kLogChannel = kInputMapperLogChannel;

bool g_mapperInitialized = false;

std::array<InputAction, kMaxInputActions> g_mappedActions{};
std::array<InputAxisMapping, kMaxInputAxes> g_mappedAxes{};

// Previous-frame action state for pressed/released detection.
std::array<bool, kMaxInputActions> g_actionDown{};
std::array<bool, kMaxInputActions> g_prevActionDown{};

/// Finds the matching object or resource for mapped action.
InputAction *find_mapped_action(const char *name) noexcept {
  if (name == nullptr) {
    return nullptr;
  }
  for (auto &a : g_mappedActions) {
    if (a.occupied && (std::strcmp(a.name, name) == 0)) {
      return &a;
    }
  }
  return nullptr;
}

/// Finds the matching object or resource for mapped axis.
InputAxisMapping *find_mapped_axis(const char *name) noexcept {
  if (name == nullptr) {
    return nullptr;
  }
  for (auto &a : g_mappedAxes) {
    if (a.occupied && (std::strcmp(a.name, name) == 0)) {
      return &a;
    }
  }
  return nullptr;
}

/// Whether the binding is active this frame. A button pressed during the
/// frame counts even if it was released again before the frame ended:
/// action edges come from comparing this with the previous frame, so
/// without it a tap shorter than a frame would never fire its action.
bool evaluate_binding(const InputBinding &binding) noexcept {
  switch (binding.type) {
  case InputBindingType::Key:
    return (binding.code >= 0) &&
           (is_key_down(binding.code) || is_key_pressed(binding.code));
  case InputBindingType::MouseButton:
    return (binding.code >= 0) && (is_mouse_button_down(binding.code) ||
                                   is_mouse_button_pressed(binding.code));
  case InputBindingType::GamepadButton:
    // A binding names no controller, so any connected one drives it.
    return any_gamepad_button_down(binding.code) ||
           any_gamepad_button_pressed(binding.code);
  case InputBindingType::GamepadAxis: {
    const float raw = any_gamepad_axis_value(binding.code);
    const float scaled = raw * binding.axisScale;
    return (scaled >= binding.axisThreshold) ||
           (scaled <= -binding.axisThreshold);
  }
  }
  return false;
}

float evaluate_axis_source(const InputAxisSource &src) noexcept {
  switch (src.type) {
  case AxisSourceType::KeyPair: {
    const bool neg = (src.negativeKey >= 0) && is_key_down(src.negativeKey);
    const bool pos = (src.positiveKey >= 0) && is_key_down(src.positiveKey);
    if (neg == pos) {
      return 0.0F;
    }
    return (pos ? 1.0F : -1.0F) * src.scale;
  }
  case AxisSourceType::GamepadAxis: {
    if (src.axisIndex < 0) {
      return 0.0F;
    }
    const int rawDeadZone = static_cast<int>(src.deadZone * 32767.0F);
    const float raw = any_gamepad_axis_value(src.axisIndex, rawDeadZone);
    return raw * src.scale;
  }
  case AxisSourceType::MouseDeltaX:
    return static_cast<float>(mouse_state().deltaX) * src.scale;
  case AxisSourceType::MouseDeltaY:
    return static_cast<float>(mouse_state().deltaY) * src.scale;
  }
  return 0.0F;
}

} // namespace

// ---------------------------------------------------------------------------
// Lifecycle
// ---------------------------------------------------------------------------

bool initialize_input_mapper() noexcept {
  if (g_mapperInitialized) {
    return true;
  }
  g_mappedActions = {};
  g_mappedAxes = {};
  g_actionDown = {};
  g_prevActionDown = {};
  g_mapperInitialized = true;
  return true;
}

/// Shuts down the owning system for input mapper.
void shutdown_input_mapper() noexcept {
  g_mapperInitialized = false;
  g_mappedActions = {};
  g_mappedAxes = {};
  g_actionDown = {};
  g_prevActionDown = {};
}

// ---------------------------------------------------------------------------
// Registration
// ---------------------------------------------------------------------------

bool add_input_action(const char *name, const InputBinding *bindings,
                      std::uint32_t count) noexcept {
  if (name == nullptr) {
    return false;
  }
  const std::size_t nameLen = std::strlen(name);
  if ((nameLen == 0U) || (nameLen > kMaxInputNameLen)) {
    return false;
  }
  if ((count > 0U) && (bindings == nullptr)) {
    return false;
  }
  if (count > kMaxBindingsPerAction) {
    count = static_cast<std::uint32_t>(kMaxBindingsPerAction);
  }

  InputAction *existing = find_mapped_action(name);
  if (existing != nullptr) {
    if (existing->persisted) {
      return true; // the user's bindings outrank a script default
    }
    existing->bindingCount = count;
    for (std::uint32_t i = 0; i < count; ++i) {
      existing->bindings[i] = bindings[i];
    }
    return true;
  }

  for (auto &a : g_mappedActions) {
    if (!a.occupied) {
      std::memcpy(a.name, name, nameLen + 1U);
      a.bindingCount = count;
      for (std::uint32_t i = 0; i < count; ++i) {
        a.bindings[i] = bindings[i];
      }
      a.callback = nullptr;
      a.userData = nullptr;
      a.occupied = true;
      return true;
    }
  }

  log_message(LogLevel::Warning, kLogChannel,
              "add_input_action: no free action slots");
  return false;
}

bool add_input_axis(const char *name, const InputAxisSource *sources,
                    std::uint32_t count) noexcept {
  if (name == nullptr) {
    return false;
  }
  const std::size_t nameLen = std::strlen(name);
  if ((nameLen == 0U) || (nameLen > kMaxInputNameLen)) {
    return false;
  }
  if ((count > 0U) && (sources == nullptr)) {
    return false;
  }
  if (count > kMaxSourcesPerAxis) {
    count = static_cast<std::uint32_t>(kMaxSourcesPerAxis);
  }

  InputAxisMapping *existing = find_mapped_axis(name);
  if (existing != nullptr) {
    if (existing->persisted) {
      return true;
    }
    existing->sourceCount = count;
    for (std::uint32_t i = 0; i < count; ++i) {
      existing->sources[i] = sources[i];
    }
    return true;
  }

  for (auto &a : g_mappedAxes) {
    if (!a.occupied) {
      std::memcpy(a.name, name, nameLen + 1U);
      a.sourceCount = count;
      for (std::uint32_t i = 0; i < count; ++i) {
        a.sources[i] = sources[i];
      }
      a.callback = nullptr;
      a.userData = nullptr;
      a.occupied = true;
      return true;
    }
  }

  log_message(LogLevel::Warning, kLogChannel,
              "add_input_axis: no free axis slots");
  return false;
}

bool remove_input_action(const char *name) noexcept {
  InputAction *a = find_mapped_action(name);
  if (a == nullptr) {
    return false;
  }
  *a = InputAction{};
  return true;
}

bool remove_input_axis(const char *name) noexcept {
  InputAxisMapping *a = find_mapped_axis(name);
  if (a == nullptr) {
    return false;
  }
  *a = InputAxisMapping{};
  return true;
}

void clear_unpersisted_input_mappings() noexcept {
  for (auto &action : g_mappedActions) {
    if (action.occupied && !action.persisted) {
      action = InputAction{};
    }
  }
  for (auto &axis : g_mappedAxes) {
    if (axis.occupied && !axis.persisted) {
      axis = InputAxisMapping{};
    }
  }
}

std::size_t unpersisted_input_action_count() noexcept {
  std::size_t count = 0U;
  for (const auto &action : g_mappedActions) {
    count += (action.occupied && !action.persisted) ? 1U : 0U;
  }
  return count;
}

std::size_t unpersisted_input_axis_count() noexcept {
  std::size_t count = 0U;
  for (const auto &axis : g_mappedAxes) {
    count += (axis.occupied && !axis.persisted) ? 1U : 0U;
  }
  return count;
}

// ---------------------------------------------------------------------------
// Callback registration
// ---------------------------------------------------------------------------

/// Drops every callback registration while keeping the key mappings.
void clear_action_callbacks() noexcept {
  for (auto &action : g_mappedActions) {
    action.callback = nullptr;
    action.userData = nullptr;
  }
  for (auto &axis : g_mappedAxes) {
    axis.callback = nullptr;
    axis.userData = nullptr;
  }
}

bool set_action_callback(const char *name, ActionCallback cb,
                         void *userData) noexcept {
  InputAction *a = find_mapped_action(name);
  if (a == nullptr) {
    return false;
  }
  a->callback = cb;
  a->userData = userData;
  return true;
}

/// Sets the requested value for axis callback.
bool set_axis_callback(const char *name, AxisCallback cb,
                       void *userData) noexcept {
  InputAxisMapping *a = find_mapped_axis(name);
  if (a == nullptr) {
    return false;
  }
  a->callback = cb;
  a->userData = userData;
  return true;
}

// ---------------------------------------------------------------------------
// Polling
// ---------------------------------------------------------------------------

bool is_mapped_action_down(const char *name) noexcept {
  const InputAction *a = find_mapped_action(name);
  if (a == nullptr) {
    return false;
  }
  for (std::uint32_t i = 0; i < a->bindingCount; ++i) {
    if (evaluate_binding(a->bindings[i])) {
      return true;
    }
  }
  return false;
}

namespace {

/// Whether the action's active state changed to `nowActive`: inside a
/// fixed step between the step before's snapshot and this one's, outside
/// one between the mapper's last two frames.
bool mapped_action_became(const char *name, bool nowActive) noexcept {
  const InputAction *action = find_mapped_action(name);
  if (action == nullptr) {
    return false;
  }
  bool now = false;
  bool before = false;
  if (input_step_current()) {
    now = is_mapped_action_down(name);
    input_step_use_previous(true);
    before = is_mapped_action_down(name);
    input_step_use_previous(false);
  } else {
    const auto slot = static_cast<std::size_t>(action - g_mappedActions.data());
    now = g_actionDown[slot];
    before = g_prevActionDown[slot];
  }
  return (now == nowActive) && (before != nowActive);
}

} // namespace

bool is_mapped_action_pressed(const char *name) noexcept {
  return mapped_action_became(name, true);
}

bool is_mapped_action_released(const char *name) noexcept {
  return mapped_action_became(name, false);
}

/// Combines all of the axis's sources, keeping the one with the largest
/// absolute value.
float mapped_axis_value(const char *name) noexcept {
  const InputAxisMapping *a = find_mapped_axis(name);
  if (a == nullptr) {
    return 0.0F;
  }
  float result = 0.0F;
  for (std::uint32_t i = 0; i < a->sourceCount; ++i) {
    const float val = evaluate_axis_source(a->sources[i]);
    if ((val > 0.0F ? val : -val) > (result > 0.0F ? result : -result)) {
      result = val;
    }
  }
  return result;
}

// ---------------------------------------------------------------------------
// Runtime rebinding
// ---------------------------------------------------------------------------

bool rebind_action(const char *actionName, std::uint32_t bindingIndex,
                   const InputBinding &newBinding) noexcept {
  InputAction *a = find_mapped_action(actionName);
  if (a == nullptr) {
    return false;
  }
  if (bindingIndex >= a->bindingCount) {
    if ((bindingIndex == a->bindingCount) &&
        (a->bindingCount < kMaxBindingsPerAction)) {
      a->bindings[a->bindingCount] = newBinding;
      ++a->bindingCount;
      a->persisted = true;
      return true;
    }
    return false;
  }
  a->bindings[bindingIndex] = newBinding;
  a->persisted = true;
  return true;
}

// ---------------------------------------------------------------------------
// Per-frame processing
// ---------------------------------------------------------------------------

void input_mapper_begin_frame() noexcept { g_prevActionDown = g_actionDown; }

/// Every event reaches the mapper through the device state that
/// input_process_event maintains (is_key_down, mouse_state, ...), which is
/// also what a fixed step's snapshot replaces; nothing is kept here.
void input_mapper_process_event(const PlatformEvent & /*event*/) noexcept {}

void input_mapper_end_frame() noexcept {
  for (std::size_t i = 0; i < kMaxInputActions; ++i) {
    if (!g_mappedActions[i].occupied) {
      g_actionDown[i] = false;
      continue;
    }
    bool down = false;
    for (std::uint32_t b = 0; b < g_mappedActions[i].bindingCount; ++b) {
      if (evaluate_binding(g_mappedActions[i].bindings[b])) {
        down = true;
        break;
      }
    }
    g_actionDown[i] = down;

      if (g_mappedActions[i].callback != nullptr) {
      if (down && !g_prevActionDown[i]) {
        g_mappedActions[i].callback(g_mappedActions[i].name, true,
                                    g_mappedActions[i].userData);
      } else if (!down && g_prevActionDown[i]) {
        g_mappedActions[i].callback(g_mappedActions[i].name, false,
                                    g_mappedActions[i].userData);
      }
    }
  }

  for (std::size_t i = 0; i < kMaxInputAxes; ++i) {
    if (!g_mappedAxes[i].occupied || (g_mappedAxes[i].callback == nullptr)) {
      continue;
    }
    float result = 0.0F;
    for (std::uint32_t s = 0; s < g_mappedAxes[i].sourceCount; ++s) {
      const float val = evaluate_axis_source(g_mappedAxes[i].sources[s]);
      if ((val > 0.0F ? val : -val) > (result > 0.0F ? result : -result)) {
        result = val;
      }
    }
    g_mappedAxes[i].callback(g_mappedAxes[i].name, result,
                             g_mappedAxes[i].userData);
  }
}

const std::array<InputAction, kMaxInputActions> &mapped_actions() noexcept {
  return g_mappedActions;
}

const std::array<InputAxisMapping, kMaxInputAxes> &mapped_axes() noexcept {
  return g_mappedAxes;
}

void replace_mappings(
    const std::array<InputAction, kMaxInputActions> &actions,
    const std::array<InputAxisMapping, kMaxInputAxes> &axes) noexcept {
  g_mappedActions = actions;
  g_mappedAxes = axes;
  g_actionDown = {};
  g_prevActionDown = {};
}

} // namespace engine::core
