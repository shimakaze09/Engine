// Implements input map behavior for the Engine core engine.

#include "engine/core/input_map.h"
#include "engine/core/atomic_file.h"
#include "engine/core/input_state.h"
#include "engine/core/json.h"
#include "engine/core/logging.h"
#include "engine/core/project_data.h"
#include "input_steps_internal.h"

#include <array>
#include <cmath>
#include <cstdio>
#include <cstring>
#include <memory>
#include <new>

namespace engine::core {

namespace {

constexpr const char *kLogChannel = "InputMapper";

bool g_mapperInitialized = false;

std::array<InputAction, kMaxInputActions> g_mappedActions{};
std::array<InputAxisMapping, kMaxInputAxes> g_mappedAxes{};

// Previous-frame action state for pressed/released detection.
std::array<bool, kMaxInputActions> g_actionDown{};
std::array<bool, kMaxInputActions> g_prevActionDown{};

/// Staging for a parsed bindings document; committed only after it validates.
struct StagedBindings final {
  std::array<InputAction, kMaxInputActions> actions{};
  std::array<InputAxisMapping, kMaxInputAxes> axes{};
};

/// Decodes a parsed entry name into its fixed slot. The runtime identity is
/// the authored text, so JSON escapes are resolved here (the writer escapes
/// again on save, which keeps a document stable across load/save cycles). A
/// missing, malformed, empty, or overlong decoded name rejects the whole
/// load instead of committing a truncated or blank identity; `outName` is
/// the slot's full kMaxInputNameLen + 1 bytes.
bool parse_entry_name(const JsonParser &parser, const JsonValue &entry,
                      char *outName, const char *what) noexcept {
  JsonValue nameVal{};
  if (!parser.get_object_field(entry, "name", &nameVal) ||
      !parser.copy_string_strict(nameVal, outName, kMaxInputNameLen + 1U) ||
      (outName[0] == '\0')) {
    char msg[128] = {};
    std::snprintf(msg, sizeof(msg),
                  "load_input_bindings: %s entry has a missing/invalid name",
                  what);
    log_message(LogLevel::Error, kLogChannel, msg);
    return false;
  }
  return true;
}

/// Logs the one shape of field rejection the optional readers below share.
void log_malformed_field(const char *what, const char *key) noexcept {
  char msg[160] = {};
  std::snprintf(msg, sizeof(msg),
                "load_input_bindings: %s field '%s' is malformed; rejecting "
                "the document",
                what, key);
  log_message(LogLevel::Error, kLogChannel, msg);
}

/// Reads an optional unsigned field: absent leaves `*out` at its default and
/// succeeds; present-but-malformed fails so the load rejects the document
/// instead of committing a default in place of what the author wrote.
bool read_optional_uint_field(const JsonParser &parser, const JsonValue &entry,
                              const char *key, std::uint32_t *out,
                              const char *what) noexcept {
  JsonValue field{};
  if (!parser.get_object_field(entry, key, &field)) {
    return true;
  }
  if (!parser.as_uint(field, out)) {
    log_malformed_field(what, key);
    return false;
  }
  return true;
}

// Numeric bounds a persisted document must respect: a scancode,
// gamepad button or axis index never exceeds this, a dead zone is a
// fraction, and a scale past this is a typo, not a setting. A document
// outside them is refused whole, so no field can later be cast to int
// out of range.
constexpr std::uint32_t kMaxInputCode = 4096U;
constexpr float kMaxInputScale = 1000.0F;

// The bindings document's format version. A document without the key is
// the unversioned form written before it existed, which is the same shape
// and the same codes, so it reads as version 1. Any other version is
// refused: a reader never guesses at a format it does not know.
constexpr std::uint32_t kInputBindingsVersion = 1U;

/// True for a key, button or axis index the mapper can hold: within the
/// bound, or the struct's own "unset" sentinel (-1) an absent field keeps.
bool input_code_in_range(std::uint32_t code) noexcept {
  return (code <= kMaxInputCode) || (code == static_cast<std::uint32_t>(-1));
}

/// Float counterpart of read_optional_uint_field with the same contract.
bool read_optional_float_field(const JsonParser &parser,
                               const JsonValue &entry, const char *key,
                               float *out, const char *what) noexcept {
  JsonValue field{};
  if (!parser.get_object_field(entry, key, &field)) {
    return true;
  }
  if (!parser.as_float(field, out)) {
    log_malformed_field(what, key);
    return false;
  }
  return true;
}

/// Reads an optional array field: absent yields an empty array and
/// succeeds; a present value of any other type fails the load.
bool read_optional_array_field(const JsonParser &parser,
                               const JsonValue &entry, const char *key,
                               JsonValue *out, const char *what) noexcept {
  *out = JsonValue{};
  if (!parser.get_object_field(entry, key, out)) {
    return true;
  }
  if (out->type != JsonValue::Type::Array) {
    log_malformed_field(what, key);
    return false;
  }
  return true;
}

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

// File I/O helpers (platform-agnostic, used for JSON persistence).
bool open_file_for_read(const char *path, FILE **outFile) noexcept {
  if ((path == nullptr) || (outFile == nullptr)) {
    return false;
  }
#if defined(_MSC_VER) || defined(_WIN32)
  *outFile = nullptr;
  return fopen_s(outFile, path, "rb") == 0;
#else
  *outFile = std::fopen(path, "rb");
  return *outFile != nullptr;
#endif
}

/// Reads text file data.
bool read_text_file(const char *path, std::unique_ptr<char[]> *outBuffer,
                    std::size_t *outSize) noexcept {
  FILE *file = nullptr;
  if (!open_file_for_read(path, &file) || (file == nullptr)) {
    return false;
  }
  std::fseek(file, 0, SEEK_END);
  const long fileSize = std::ftell(file);
  std::fseek(file, 0, SEEK_SET);
  if (fileSize <= 0) {
    std::fclose(file);
    return false;
  }
  const auto size = static_cast<std::size_t>(fileSize);
  std::unique_ptr<char[]> buffer(new (std::nothrow) char[size + 1U]);
  if (buffer == nullptr) {
    std::fclose(file);
    return false;
  }
  const std::size_t readCount = std::fread(buffer.get(), 1U, size, file);
  const bool hitError = std::ferror(file) != 0;
  std::fclose(file);
  if (hitError || (readCount != size)) {
    return false;
  }
  buffer[size] = '\0';
  *outSize = size;
  outBuffer->swap(buffer);
  return true;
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

/// Returns whether is mapped action pressed.
bool is_mapped_action_pressed(const char *name) noexcept {
  if (name == nullptr) {
    return false;
  }
  // Inside a fixed step an action is pressed when it is active in this
  // step and was not in the step before, both read from the snapshots.
  if (input_step_current()) {
    const bool now = is_mapped_action_down(name);
    input_step_use_previous(true);
    const bool before = is_mapped_action_down(name);
    input_step_use_previous(false);
    return now && !before;
  }

  for (std::size_t i = 0; i < kMaxInputActions; ++i) {
    if (g_mappedActions[i].occupied &&
        (std::strcmp(g_mappedActions[i].name, name) == 0)) {
      return g_actionDown[i] && !g_prevActionDown[i];
    }
  }
  return false;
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

// ---------------------------------------------------------------------------
// JSON persistence
// ---------------------------------------------------------------------------

bool input_bindings_default_path(char *outBuffer,
                                 std::size_t bufferCapacity) noexcept {
  if ((outBuffer == nullptr) || (bufferCapacity == 0U)) {
    return false;
  }

  char projectDir[1024] = {};
  if (!project_data_dir(projectDir, sizeof(projectDir))) {
    return false;
  }

  const int written = std::snprintf(outBuffer, bufferCapacity,
                                    "%s/input_bindings.json", projectDir);
  return (written > 0) && (static_cast<std::size_t>(written) < bufferCapacity);
}

namespace {

/// Writes the whole bindings document. The one writer both savers share,
/// so the file and the buffer form cannot drift apart.
void write_bindings_document(JsonWriter &writer) noexcept {
  writer.begin_object();
  writer.write_uint("version", kInputBindingsVersion);

  writer.begin_array("actions");
  for (std::size_t i = 0; i < kMaxInputActions; ++i) {
    if (!g_mappedActions[i].occupied) {
      continue;
    }
    writer.begin_object();
    writer.write_string("name", g_mappedActions[i].name);
    writer.begin_array("bindings");
    for (std::uint32_t b = 0; b < g_mappedActions[i].bindingCount; ++b) {
      const auto &binding = g_mappedActions[i].bindings[b];
      writer.begin_object();
      writer.write_uint("type", static_cast<std::uint32_t>(binding.type));
      writer.write_uint("code", static_cast<std::uint32_t>(binding.code));
      writer.write_float("axis_threshold", binding.axisThreshold);
      writer.write_float("axis_scale", binding.axisScale);
      writer.end_object();
    }
    writer.end_array();
    writer.end_object();
  }
  writer.end_array();

  writer.begin_array("axes");
  for (std::size_t i = 0; i < kMaxInputAxes; ++i) {
    if (!g_mappedAxes[i].occupied) {
      continue;
    }
    writer.begin_object();
    writer.write_string("name", g_mappedAxes[i].name);
    writer.begin_array("sources");
    for (std::uint32_t s = 0; s < g_mappedAxes[i].sourceCount; ++s) {
      const auto &src = g_mappedAxes[i].sources[s];
      writer.begin_object();
      writer.write_uint("type", static_cast<std::uint32_t>(src.type));
      writer.write_uint("negative_key",
                        static_cast<std::uint32_t>(src.negativeKey));
      writer.write_uint("positive_key",
                        static_cast<std::uint32_t>(src.positiveKey));
      writer.write_uint("axis_index",
                        static_cast<std::uint32_t>(src.axisIndex));
      writer.write_float("scale", src.scale);
      writer.write_float("dead_zone", src.deadZone);
      writer.end_object();
    }
    writer.end_array();
    writer.end_object();
  }
  writer.end_array();

  writer.end_object();
}

} // namespace

bool save_input_bindings(const char *path) noexcept {
  JsonWriter writer{};
  write_bindings_document(writer);

  if (writer.failed()) {
    log_message(LogLevel::Error, kLogChannel,
                "save_input_bindings: JSON serialization failed");
    return false;
  }

  if ((path == nullptr) ||
      !atomic_write_file(path, writer.result(), writer.result_size())) {
    log_message(LogLevel::Error, kLogChannel,
                "save_input_bindings: atomic file write failed");
    return false;
  }
  return true;
}

/// Loads the requested resource for input bindings.
bool load_input_bindings(const char *path) noexcept {
  std::size_t fileSize = 0U;
  std::unique_ptr<char[]> fileBuffer{};
  if (!read_text_file(path, &fileBuffer, &fileSize)) {
    log_message(LogLevel::Error, kLogChannel,
                "load_input_bindings: failed to read file");
    return false;
  }
  return load_input_bindings_from_buffer(fileBuffer.get(), fileSize);
}

/// Saves the requested resource for input bindings to buffer.
bool save_input_bindings_to_buffer(char *buffer, std::size_t capacity,
                                   std::size_t *outSize) noexcept {
  if ((buffer == nullptr) || (outSize == nullptr) || (capacity < 2U)) {
    return false;
  }

  JsonWriter writer{};
  write_bindings_document(writer);

  if (writer.failed()) {
    return false;
  }

  const std::size_t resultSize = writer.result_size();
  if ((resultSize + 1U) > capacity) {
    return false;
  }

  std::memcpy(buffer, writer.result(), resultSize);
  buffer[resultSize] = '\0';
  *outSize = resultSize;
  return true;
}

/// Loads the requested resource for input bindings from buffer.
bool load_input_bindings_from_buffer(const char *buffer,
                                     std::size_t size) noexcept {
  if ((buffer == nullptr) || (size == 0U)) {
    return false;
  }

  JsonParser parser{};
  if (!parser.parse(buffer, size)) {
    log_message(LogLevel::Error, kLogChannel,
                "load_input_bindings: JSON parse failed");
    return false;
  }
  // Every member the loader looks up is recorded, so the ones it never
  // looks up (a newer build's field, a typo) are named once it has loaded.
  JsonReadTracker readTracker{};
  if (readTracker.reset_for(buffer, size)) {
    parser.set_read_tracker(&readTracker);
  }

  const JsonValue *root = parser.root();
  if ((root == nullptr) || (root->type != JsonValue::Type::Object)) {
    log_message(LogLevel::Error, kLogChannel,
                "load_input_bindings: root is not an object");
    return false;
  }

  std::uint32_t version = kInputBindingsVersion;
  if (!read_optional_uint_field(parser, *root, "version", &version,
                                "document")) {
    return false;
  }
  if (version != kInputBindingsVersion) {
    char msg[128] = {};
    std::snprintf(msg, sizeof(msg),
                  "load_input_bindings: unsupported version %u (this build "
                  "reads %u); rejecting the document",
                  static_cast<unsigned>(version),
                  static_cast<unsigned>(kInputBindingsVersion));
    log_message(LogLevel::Error, kLogChannel, msg);
    return false;
  }

  JsonValue actionsVal{};
  JsonValue axesVal{};
  const bool shapeValid =
      parser.get_object_field(*root, "actions", &actionsVal) &&
      (actionsVal.type == JsonValue::Type::Array) &&
      parser.get_object_field(*root, "axes", &axesVal) &&
      (axesVal.type == JsonValue::Type::Array);
  if (!shapeValid) {
    log_message(LogLevel::Error, kLogChannel,
                "load_input_bindings: missing actions/axes arrays");
    return false;
  }

  std::unique_ptr<StagedBindings> staged(new (std::nothrow) StagedBindings());
  if (staged == nullptr) {
    return false;
  }

  {
    const std::size_t count = parser.array_size(actionsVal);
    if (count > kMaxInputActions) {
      log_message(LogLevel::Error, kLogChannel,
                  "load_input_bindings: actions array exceeds capacity; "
                  "rejecting the document");
      return false;
    }
    for (std::size_t i = 0; i < count; ++i) {
      JsonValue actionVal{};
      if (!parser.get_array_element(actionsVal, i, &actionVal) ||
          (actionVal.type != JsonValue::Type::Object)) {
        log_message(LogLevel::Error, kLogChannel,
                    "load_input_bindings: action entry is not an object");
        return false;
      }

      InputAction action{};
      action.occupied = true;
      action.persisted = true;

      if (!parse_entry_name(parser, actionVal, action.name, "action")) {
        return false;
      }

      // Every binding field is optional (the struct default applies) but
      // never lenient: a present value that fails to parse rejects the
      // document, so a default can never be committed and re-saved in
      // place of an authored value.
      JsonValue bindingsVal{};
      if (!read_optional_array_field(parser, actionVal, "bindings",
                                     &bindingsVal, "action")) {
        return false;
      }
      {
        const std::size_t bCount = parser.array_size(bindingsVal);
        if (bCount > kMaxBindingsPerAction) {
          log_message(LogLevel::Error, kLogChannel,
                      "load_input_bindings: an action's bindings exceed "
                      "capacity; rejecting the document");
          return false;
        }
        for (std::size_t b = 0; b < bCount; ++b) {
          JsonValue bVal{};
          if (!parser.get_array_element(bindingsVal, b, &bVal) ||
              (bVal.type != JsonValue::Type::Object)) {
            log_message(LogLevel::Error, kLogChannel,
                        "load_input_bindings: binding is not an object");
            return false;
          }

          InputBinding binding{};
          std::uint32_t type = static_cast<std::uint32_t>(binding.type);
          std::uint32_t code = static_cast<std::uint32_t>(binding.code);
          if (!read_optional_uint_field(parser, bVal, "type", &type,
                                        "binding") ||
              !read_optional_uint_field(parser, bVal, "code", &code,
                                        "binding") ||
              !read_optional_float_field(parser, bVal, "axis_threshold",
                                         &binding.axisThreshold, "binding") ||
              !read_optional_float_field(parser, bVal, "axis_scale",
                                         &binding.axisScale, "binding")) {
            return false;
          }
          if (type > static_cast<std::uint32_t>(InputBindingType::GamepadAxis)) {
            log_message(LogLevel::Error, kLogChannel,
                        "load_input_bindings: binding type out of range");
            return false;
          }
          if (!input_code_in_range(code) ||
              (std::fabs(binding.axisThreshold) > 1.0F) ||
              (std::fabs(binding.axisScale) > kMaxInputScale)) {
            log_message(LogLevel::Error, kLogChannel,
                        "load_input_bindings: binding code, threshold or "
                        "scale out of range; rejecting the document");
            return false;
          }
          binding.type = static_cast<InputBindingType>(type);
          binding.code = static_cast<int>(code);

          action.bindings[action.bindingCount] = binding;
          ++action.bindingCount;
        }
      }

      for (auto &slot : staged->actions) {
        if (!slot.occupied) {
          slot = action;
          break;
        }
      }
    }
  }

  {
    const std::size_t count = parser.array_size(axesVal);
    if (count > kMaxInputAxes) {
      log_message(LogLevel::Error, kLogChannel,
                  "load_input_bindings: axes array exceeds capacity; "
                  "rejecting the document");
      return false;
    }
    for (std::size_t i = 0; i < count; ++i) {
      JsonValue axisVal{};
      if (!parser.get_array_element(axesVal, i, &axisVal) ||
          (axisVal.type != JsonValue::Type::Object)) {
        log_message(LogLevel::Error, kLogChannel,
                    "load_input_bindings: axis entry is not an object");
        return false;
      }

      InputAxisMapping axis{};
      axis.occupied = true;
      axis.persisted = true;

      if (!parse_entry_name(parser, axisVal, axis.name, "axis")) {
        return false;
      }

      // Source fields follow the binding-field contract above: optional,
      // never lenient.
      JsonValue sourcesVal{};
      if (!read_optional_array_field(parser, axisVal, "sources", &sourcesVal,
                                     "axis")) {
        return false;
      }
      {
        const std::size_t sCount = parser.array_size(sourcesVal);
        if (sCount > kMaxSourcesPerAxis) {
          log_message(LogLevel::Error, kLogChannel,
                      "load_input_bindings: an axis's sources exceed "
                      "capacity; rejecting the document");
          return false;
        }
        for (std::size_t s = 0; s < sCount; ++s) {
          JsonValue sVal{};
          if (!parser.get_array_element(sourcesVal, s, &sVal) ||
              (sVal.type != JsonValue::Type::Object)) {
            log_message(LogLevel::Error, kLogChannel,
                        "load_input_bindings: axis source is not an object");
            return false;
          }

          InputAxisSource src{};
          std::uint32_t type = static_cast<std::uint32_t>(src.type);
          std::uint32_t negativeKey =
              static_cast<std::uint32_t>(src.negativeKey);
          std::uint32_t positiveKey =
              static_cast<std::uint32_t>(src.positiveKey);
          std::uint32_t axisIndex = static_cast<std::uint32_t>(src.axisIndex);
          if (!read_optional_uint_field(parser, sVal, "type", &type,
                                        "axis source") ||
              !read_optional_uint_field(parser, sVal, "negative_key",
                                        &negativeKey, "axis source") ||
              !read_optional_uint_field(parser, sVal, "positive_key",
                                        &positiveKey, "axis source") ||
              !read_optional_uint_field(parser, sVal, "axis_index",
                                        &axisIndex, "axis source") ||
              !read_optional_float_field(parser, sVal, "scale", &src.scale,
                                         "axis source") ||
              !read_optional_float_field(parser, sVal, "dead_zone",
                                         &src.deadZone, "axis source")) {
            return false;
          }
          if (type > static_cast<std::uint32_t>(AxisSourceType::MouseDeltaY)) {
            log_message(LogLevel::Error, kLogChannel,
                        "load_input_bindings: axis source type out of range");
            return false;
          }
          if (!input_code_in_range(negativeKey) ||
              !input_code_in_range(positiveKey) ||
              !input_code_in_range(axisIndex) ||
              (std::fabs(src.scale) > kMaxInputScale) ||
              (src.deadZone < 0.0F) || (src.deadZone > 1.0F)) {
            log_message(LogLevel::Error, kLogChannel,
                        "load_input_bindings: axis source key, index, scale "
                        "or dead zone out of range; rejecting the document");
            return false;
          }
          src.type = static_cast<AxisSourceType>(type);
          src.negativeKey = static_cast<int>(negativeKey);
          src.positiveKey = static_cast<int>(positiveKey);
          src.axisIndex = static_cast<int>(axisIndex);

          axis.sources[axis.sourceCount] = src;
          ++axis.sourceCount;
        }
      }

      for (auto &slot : staged->axes) {
        if (!slot.occupied) {
          slot = axis;
          break;
        }
      }
    }
  }

  g_mappedActions = staged->actions;
  g_mappedAxes = staged->axes;
  g_actionDown = {};
  g_prevActionDown = {};
  static_cast<void>(json_log_unread_members(
      *root, readTracker, kLogChannel, "input bindings",
      "it is lost the next time the bindings are saved"));
  return true;
}

} // namespace engine::core
