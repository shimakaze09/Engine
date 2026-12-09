// The input mapper's data: bindings, actions, axis sources and axes, and
// their capacities. A component of their own below the mapper, so the
// mapper's run-time half and its bindings document can share them without
// depending on each other.

#pragma once

#include <cstddef>
#include <cstdint>

namespace engine::core {

// ---------------------------------------------------------------------------
// Input Binding — a single physical input source that can trigger an action.
// ---------------------------------------------------------------------------

enum class InputBindingType : std::uint8_t {
  Key,
  MouseButton,
  GamepadButton,
  GamepadAxis
};

/// One physical binding: type (key/mouse/gamepad) plus its code.
struct InputBinding final {
  InputBindingType type = InputBindingType::Key;
  int code = -1;
  float axisThreshold = 0.5F;
  float axisScale = 1.0F;
};

// ---------------------------------------------------------------------------
// Input Action — a named digital trigger with multiple bindings.
// ---------------------------------------------------------------------------

inline constexpr std::size_t kMaxInputActions = 64U;
inline constexpr std::size_t kMaxBindingsPerAction = 8U;
inline constexpr std::size_t kMaxInputNameLen = 63U;

using ActionCallback = void (*)(const char *actionName, bool pressed,
                                void *userData) noexcept;

/// Named action: up to 8 bindings and an optional callback.
struct InputAction final {
  char name[kMaxInputNameLen + 1U] = {};
  InputBinding bindings[kMaxBindingsPerAction] = {};
  std::uint32_t bindingCount = 0U;
  ActionCallback callback = nullptr;
  void *userData = nullptr;
  bool occupied = false;
  /// True once the user rebound the action or a loaded bindings document
  /// restored it: a script registering the same name afterwards supplies
  /// a default and leaves these bindings alone.
  bool persisted = false;
};

// ---------------------------------------------------------------------------
// Axis Source — a single source contributing to an axis value.
// ---------------------------------------------------------------------------

enum class AxisSourceType : std::uint8_t {
  KeyPair,
  GamepadAxis,
  MouseDeltaX,
  MouseDeltaY
};

/// One axis source (key pair, gamepad axis, or mouse delta).
struct InputAxisSource final {
  AxisSourceType type = AxisSourceType::KeyPair;
  int negativeKey = -1;
  int positiveKey = -1;
  int axisIndex = -1;
  float scale = 1.0F;
  float deadZone = 0.15F;
};

// ---------------------------------------------------------------------------
// Input Axis Mapping — a named analog axis with multiple sources.
// ---------------------------------------------------------------------------

inline constexpr std::size_t kMaxInputAxes = 64U;
inline constexpr std::size_t kMaxSourcesPerAxis = 8U;

using AxisCallback = void (*)(const char *axisName, float value,
                              void *userData) noexcept;

/// Named axis: up to 8 sources and an optional callback.
struct InputAxisMapping final {
  char name[kMaxInputNameLen + 1U] = {};
  InputAxisSource sources[kMaxSourcesPerAxis] = {};
  std::uint32_t sourceCount = 0U;
  AxisCallback callback = nullptr;
  void *userData = nullptr;
  bool occupied = false;
  /// As InputAction::persisted: a restored or user-edited axis keeps its
  /// sources when a script registers the name again.
  bool persisted = false;
};

} // namespace engine::core
