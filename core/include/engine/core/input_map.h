// Declares input map types and APIs for the Engine core engine.

#pragma once

#include <cstddef>
#include <cstdint>

namespace engine::core {

struct PlatformEvent;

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

// ---------------------------------------------------------------------------
// InputMapper — lifecycle
// ---------------------------------------------------------------------------

bool initialize_input_mapper() noexcept;
/// Shuts down the owning system for input mapper.
void shutdown_input_mapper() noexcept;
// Drops every action/axis callback registration (script-owned userData)
// while keeping the persisted key mappings; part of the run-scoped input
// reset.
void clear_action_callbacks() noexcept;

/// Removes every action and axis that neither a bindings document nor a
/// rebinding made persistent -- the ones scripts registered -- so none
/// outlives the run that registered it. Persisted ones stay.
void clear_unpersisted_input_mappings() noexcept;
/// Live actions a script registered (see clear_unpersisted_input_mappings).
std::size_t unpersisted_input_action_count() noexcept;
/// Live axes a script registered (see clear_unpersisted_input_mappings).
std::size_t unpersisted_input_axis_count() noexcept;

// ---------------------------------------------------------------------------
// Registration
// ---------------------------------------------------------------------------

bool add_input_action(const char *name, const InputBinding *bindings,
                      std::uint32_t count) noexcept;
/// Registers a named axis with its sources; false on duplicate/full.
bool add_input_axis(const char *name, const InputAxisSource *sources,
                    std::uint32_t count) noexcept;
/// Unregisters the named action; false when unknown.
bool remove_input_action(const char *name) noexcept;
/// Unregisters the named axis; false when unknown.
bool remove_input_axis(const char *name) noexcept;

// ---------------------------------------------------------------------------
// Callback registration
// ---------------------------------------------------------------------------

bool set_action_callback(const char *name, ActionCallback cb,
                         void *userData = nullptr) noexcept;
/// Sets the requested value for axis callback.
bool set_axis_callback(const char *name, AxisCallback cb,
                       void *userData = nullptr) noexcept;

// ---------------------------------------------------------------------------
// Polling (alternative to callbacks)
// ---------------------------------------------------------------------------

bool is_mapped_action_down(const char *name) noexcept;
/// Whether the action became active: inside a fixed step, active in this
/// step's snapshot and not in the step before's; outside one, since the
/// mapper's last frame. A binding is active in the step its tap lands in,
/// so a tap shorter than a step still presses once.
bool is_mapped_action_pressed(const char *name) noexcept;
/// Whether the action stopped being active, compared as
/// is_mapped_action_pressed compares: a tap shorter than a step releases
/// in the step after the one it pressed in, and a focus loss releases a
/// held action once. False for an unknown or null name.
bool is_mapped_action_released(const char *name) noexcept;
/// Combined value of the mapped axis in [-1, 1].
float mapped_axis_value(const char *name) noexcept;

// ---------------------------------------------------------------------------
// Runtime rebinding (P1-M2-C2a)
// ---------------------------------------------------------------------------

bool rebind_action(const char *actionName, std::uint32_t bindingIndex,
                   const InputBinding &newBinding) noexcept;

// ---------------------------------------------------------------------------
// Per-frame processing — called from the main input loop.
// ---------------------------------------------------------------------------

void input_mapper_process_event(const PlatformEvent &event) noexcept;
/// Starts an input frame (captures pressed-edge state).
void input_mapper_begin_frame() noexcept;
/// Ends the input frame (clears per-frame edges).
void input_mapper_end_frame() noexcept;

// ---------------------------------------------------------------------------
// JSON persistence (P1-M2-C2b)
// ---------------------------------------------------------------------------

/// Writes the per-user default bindings path (the project data directory +
/// "input_bindings.json"); false when no project is named or no save dir
/// is available.
bool input_bindings_default_path(char *outBuffer,
                                 std::size_t bufferCapacity) noexcept;

bool save_input_bindings(const char *path) noexcept;
/// Loads bindings from a JSON file; validation and transactional commit
/// follow load_input_bindings_from_buffer.
bool load_input_bindings(const char *path) noexcept;

// Save/load from in-memory buffers (for tests without file I/O).
bool save_input_bindings_to_buffer(char *buffer, std::size_t capacity,
                                   std::size_t *outSize) noexcept;
/// Loads bindings from a JSON buffer. The document is staged and validated
/// before commit: an unsupported "version" (absent reads as the current
/// one, which is the unversioned form earlier builds wrote), malformed
/// shape, non-object entries, missing/empty/
/// overlong names, out-of-range binding/source type enums, and arrays
/// beyond the fixed capacities (actions, bindings per action, axes,
/// sources per axis) reject the whole load with a diagnostic and leave
/// current bindings untouched — a document that cannot round-trip whole is
/// never partially adopted, because a later save would make the dropped
/// entries' loss permanent.
bool load_input_bindings_from_buffer(const char *buffer,
                                     std::size_t size) noexcept;

} // namespace engine::core
