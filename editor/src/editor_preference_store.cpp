// Implements the editor's stored preferences (editor_preference_store.h).

#include "editor_preference_store.h"

#include "editor_autosave.h"
#include "editor_look.h"
#include "editor_panel_windows.h"
#include "editor_panels_diagnostics.h"
#include "editor_scene_query.h"
#include "editor_session.h"
#include "editor_shortcuts.h"

#include "engine/core/cvar.h"
#include "engine/core/logging.h"
#include "engine/core/platform.h"
#include "engine/core/text_parse.h"

#include "imgui.h"
#include "imgui_internal.h"

#include <algorithm>
#include <charconv>
#include <cstdio>
#include <cstring>
#include <system_error>

namespace engine::editor {

namespace {

constexpr const char *kSectionType = "EnginePreferences";

/// The geometry the layout file stored, and whether it waits to be
/// applied.
core::WindowGeometry g_storedGeometry{};
bool g_geometryPending = false;

/// Reads a whole decimal integer: no space, no sign but '-', nothing after.
bool parse_integer(const char *text, int *out) noexcept {
  const char *const end = text + std::strlen(text);
  int parsed = 0;
  const std::from_chars_result result = std::from_chars(text, end, parsed);
  if ((result.ec != std::errc{}) || (result.ptr != end)) {
    return false;
  }
  *out = parsed;
  return true;
}

/// Reads 0 or 1.
bool parse_flag(const char *text, bool *out) noexcept {
  if (((text[0] != '0') && (text[0] != '1')) || (text[1] != '\0')) {
    return false;
  }
  *out = text[0] == '1';
  return true;
}

/// Reads a positive number: the whole token, no leading space, no
/// overflow, finite and above zero.
bool parse_positive_float(const char *text, float *out) noexcept {
  float parsed = 0.0F;
  if (!core::parse_float_token(text, &parsed) || (parsed <= 0.0F)) {
    return false;
  }
  *out = parsed;
  return true;
}

void write_flag(const char *key, bool value, ImGuiTextBuffer *out) noexcept {
  out->appendf("%s=%d\n", key, value ? 1 : 0);
}

/// Nine digits, so the number reads back exactly.
void write_float(const char *key, float value, ImGuiTextBuffer *out) noexcept {
  out->appendf("%s=%.9g\n", key, static_cast<double>(value));
}

bool read_cjk_font(const char *, const char *value) noexcept {
  choose_cjk_font(value);
  return true;
}
void write_cjk_font(const char *key, ImGuiTextBuffer *out) noexcept {
  out->appendf("%s=%s\n", key, chosen_cjk_font());
}

/// The live window's geometry; without a window (a headless run) the one
/// that was read is carried through, so such a run never forgets it.
core::WindowGeometry geometry_to_store() noexcept {
  core::WindowGeometry live{};
  const bool known = core::platform_window_geometry(&live) &&
                     (live.width > 0) && (live.height > 0);
  return known ? live : g_storedGeometry;
}

/// <width>x<height>, both positive.
bool read_window_size(const char *, const char *value) noexcept {
  const char *const end = value + std::strlen(value);
  int width = 0;
  int height = 0;
  const std::from_chars_result w = std::from_chars(value, end, width);
  if ((w.ec != std::errc{}) || (w.ptr == end) || (*w.ptr != 'x') ||
      !parse_integer(w.ptr + 1, &height) || (width <= 0) || (height <= 0)) {
    return false;
  }
  g_storedGeometry.width = width;
  g_storedGeometry.height = height;
  g_geometryPending = true;
  return true;
}
void write_window_size(const char *key, ImGuiTextBuffer *out) noexcept {
  const core::WindowGeometry geometry = geometry_to_store();
  if ((geometry.width > 0) && (geometry.height > 0)) {
    out->appendf("%s=%dx%d\n", key, geometry.width, geometry.height);
  }
}

bool read_window_maximized(const char *, const char *value) noexcept {
  int maximized = 0;
  if (!parse_integer(value, &maximized)) {
    return false;
  }
  g_storedGeometry.maximized = (maximized != 0);
  return true;
}
void write_window_maximized(const char *key, ImGuiTextBuffer *out) noexcept {
  const core::WindowGeometry geometry = geometry_to_store();
  if ((geometry.width > 0) && (geometry.height > 0)) {
    write_flag(key, geometry.maximized, out);
  }
}

bool read_gizmo_space(const char *, const char *value) noexcept {
  const bool world = std::strcmp(value, "World") == 0;
  if (!world && (std::strcmp(value, "Local") != 0)) {
    return false;
  }
  editor_session().gizmoWorldSpace = world;
  return true;
}
void write_gizmo_space(const char *key, ImGuiTextBuffer *out) noexcept {
  out->appendf("%s=%s\n", key,
               editor_session().gizmoWorldSpace ? "World" : "Local");
}

bool read_show_grid(const char *, const char *value) noexcept {
  return parse_flag(value, &editor_session().showGrid);
}
void write_show_grid(const char *key, ImGuiTextBuffer *out) noexcept {
  write_flag(key, editor_session().showGrid, out);
}

bool read_show_stats(const char *, const char *value) noexcept {
  bool shown = false;
  if (!parse_flag(value, &shown)) {
    return false;
  }
  static_cast<void>(core::cvar_set_bool(kShowStatsCvar, shown));
  return true;
}
void write_show_stats(const char *key, ImGuiTextBuffer *out) noexcept {
  write_flag(key, core::cvar_get_bool(kShowStatsCvar, false), out);
}

bool read_camera_speed(const char *, const char *value) noexcept {
  float speed = 0.0F;
  if (!parse_positive_float(value, &speed)) {
    return false;
  }
  editor_session().editorCamera.flySpeed =
      std::clamp(speed, EditorCamera::kMinFlySpeed, EditorCamera::kMaxFlySpeed);
  return true;
}
void write_camera_speed(const char *key, ImGuiTextBuffer *out) noexcept {
  write_float(key, editor_session().editorCamera.flySpeed, out);
}

bool read_icon_scale(const char *, const char *value) noexcept {
  float scale = 0.0F;
  if (!parse_positive_float(value, &scale)) {
    return false;
  }
  editor_session().iconScale =
      std::clamp(scale, kMinSceneIconScale, kMaxSceneIconScale);
  return true;
}
void write_icon_scale(const char *key, ImGuiTextBuffer *out) noexcept {
  write_float(key, editor_session().iconScale, out);
}

/// The interface scale, written only where the author changed it.
bool read_interface_scale(const char *, const char *value) noexcept {
  float scale = 0.0F;
  if (!parse_positive_float(value, &scale)) {
    return false;
  }
  set_interface_scale(scale);
  return true;
}
void write_interface_scale(const char *key, ImGuiTextBuffer *out) noexcept {
  if (interface_scale() != 1.0F) {
    write_float(key, interface_scale(), out);
  }
}

/// The UI scale the layout's sizes, which ImGui stores beside this section,
/// are for (editor_panel_windows.h). A run that draws no layout, such as the
/// project hub's, writes the one it read.
bool read_layout_scale(const char *, const char *value) noexcept {
  return parse_positive_float(value, &editor_session().layoutScale.scale);
}
void write_layout_scale(const char *key, ImGuiTextBuffer *out) noexcept {
  if (editor_session().layoutScale.scale > 0.0F) {
    write_float(key, editor_session().layoutScale.scale, out);
  }
}

bool read_autosave_minutes(const char *, const char *value) noexcept {
  int minutes = 0;
  if (!parse_integer(value, &minutes) || (minutes < 0) ||
      (minutes > kMaxAutosaveMinutes)) {
    return false;
  }
  set_autosave_minutes(minutes);
  return true;
}
void write_autosave_minutes(const char *key, ImGuiTextBuffer *out) noexcept {
  out->appendf("%s=%d\n", key, autosave_minutes());
}

/// Panel.<name>=0 or 1, one line per panel open where the default layout
/// closes it or closed where it opens it. A line for a panel this build
/// does not have is refused.
bool read_panel(const char *name, const char *value) noexcept {
  for (std::size_t i = 0U; i < kEditorPanelCount; ++i) {
    const PanelWindow &panel = panel_window(static_cast<EditorPanel>(i));
    bool shown = false;
    if (std::strcmp(panel.name, name) == 0) {
      if (!parse_flag(value, &shown)) {
        return false;
      }
      static_cast<void>(core::cvar_set_bool(panel.cvar, shown));
      return true;
    }
  }
  return false;
}
void write_panels(const char *key, ImGuiTextBuffer *out) noexcept {
  for (std::size_t i = 0U; i < kEditorPanelCount; ++i) {
    const auto id = static_cast<EditorPanel>(i);
    const PanelWindow &panel = panel_window(id);
    if (panel_shown(id) != panel.shownByDefault) {
      out->appendf("%s%s=%d\n", key, panel.name, panel.shownByDefault ? 0 : 1);
    }
  }
}

/// Shortcut.<action id>=<chord>, one line per action whose chords differ
/// from the default. The action table reports a line it refuses.
bool read_shortcut(const char *name, const char *value) noexcept {
  static_cast<void>(stage_stored_shortcut(name, value));
  return true;
}
void write_shortcuts(const char *key, ImGuiTextBuffer *out) noexcept {
  for (std::size_t i = 0U; i < editor_shortcut_count(); ++i) {
    const EditorShortcut &row = editor_shortcut_at(i);
    char chord[40] = {};
    if (editor_action_rebound(row.action) &&
        format_key_chord(row.chord, chord, sizeof(chord))) {
      out->appendf("%s%s=%s\n", key, row.id, chord);
    }
  }
}

/// One stored preference. A key ending in '.' is a family: its lines carry
/// a name between the key and the '='.
struct PreferenceLine final {
  const char *key = "";
  /// Takes a stored value, `name` being a family line's; false, with
  /// nothing changed, for one this preference cannot hold.
  bool (*read)(const char *name, const char *value) noexcept = nullptr;
  /// Appends the preference's line, or a family's lines.
  void (*write)(const char *key, ImGuiTextBuffer *out) noexcept = nullptr;
  /// What `read` takes, for the warning about a value it refused.
  const char *takes = "";
};

constexpr PreferenceLine kLines[] = {
    {"CjkFont", &read_cjk_font, &write_cjk_font, "a font file"},
    {"WindowSize", &read_window_size, &write_window_size,
     "<width>x<height>, both positive"},
    {"WindowMaximized", &read_window_maximized, &write_window_maximized,
     "0 or 1"},
    {"GizmoSpace", &read_gizmo_space, &write_gizmo_space, "World or Local"},
    {"ShowGrid", &read_show_grid, &write_show_grid, "0 or 1"},
    {"ShowStats", &read_show_stats, &write_show_stats, "0 or 1"},
    {"CameraSpeed", &read_camera_speed, &write_camera_speed,
     "a positive number"},
    {"IconScale", &read_icon_scale, &write_icon_scale, "a positive number"},
    {"InterfaceScale", &read_interface_scale, &write_interface_scale,
     "a positive number"},
    {"LayoutScale", &read_layout_scale, &write_layout_scale,
     "a positive number"},
    {"AutosaveMinutes", &read_autosave_minutes, &write_autosave_minutes,
     "0 to 60"},
    {"Panel.", &read_panel, &write_panels, "a panel's name and 0 or 1"},
    {"Shortcut.", &read_shortcut, &write_shortcuts, "an action's id"},
};

/// A stored line's parts.
struct StoredLine final {
  char key[80] = {};
  const char *value = "";
};

/// Splits `line` at its first '='; false without one or with a key longer
/// than any this build writes.
bool split_line(const char *line, StoredLine *out) noexcept {
  const char *equals = std::strchr(line, '=');
  const std::size_t length =
      (equals != nullptr) ? static_cast<std::size_t>(equals - line) : 0U;
  if ((length == 0U) || (length >= sizeof(out->key))) {
    return false;
  }
  std::memcpy(out->key, line, length);
  out->key[length] = '\0';
  out->value = equals + 1;
  return true;
}

/// The name `key` carries when it is `row`'s, "" for a single preference;
/// nullptr when it is another's.
const char *name_in_key(const PreferenceLine &row, const char *key) noexcept {
  const std::size_t length = std::strlen(row.key);
  if (row.key[length - 1U] == '.') {
    return (std::strncmp(key, row.key, length) == 0) ? key + length : nullptr;
  }
  return (std::strcmp(key, row.key) == 0) ? "" : nullptr;
}

void read_line(ImGuiContext *, ImGuiSettingsHandler *, void *,
               const char *line) noexcept {
  StoredLine stored{};
  char message[256] = {};
  if (split_line(line, &stored)) {
    for (const PreferenceLine &row : kLines) {
      const char *name = name_in_key(row, stored.key);
      if (name == nullptr) {
        continue;
      }
      if (!row.read(name, stored.value)) {
        std::snprintf(message, sizeof(message),
                      "stored preference %s=%.80s ignored: it takes %s",
                      stored.key, stored.value, row.takes);
        core::log_message(core::LogLevel::Warning, "editor", message);
      }
      return;
    }
  }
  std::snprintf(message, sizeof(message),
                "stored preference line '%.80s' is not one this editor has; "
                "its next save drops it",
                line);
  core::log_message(core::LogLevel::Warning, "editor", message);
}

void write_all(ImGuiContext *, ImGuiSettingsHandler *handler,
               ImGuiTextBuffer *buffer) noexcept {
  buffer->appendf("[%s][Editor]\n", handler->TypeName);
  for (const PreferenceLine &row : kLines) {
    row.write(row.key, buffer);
  }
  buffer->append("\n");
}

void *read_open(ImGuiContext *, ImGuiSettingsHandler *,
                const char *name) noexcept {
  // One section; any non-null entry token lets ImGui route its lines here.
  return (std::strcmp(name, "Editor") == 0)
             ? static_cast<void *>(&g_storedGeometry)
             : nullptr;
}

/// Before the layout file is read: no shortcut staged yet.
void read_init(ImGuiContext *, ImGuiSettingsHandler *) noexcept {
  begin_stored_shortcuts();
}

/// After it is read: the stored shortcuts apply together, so their
/// conflicts are judged on the final table (see commit_stored_shortcuts).
void apply_all(ImGuiContext *, ImGuiSettingsHandler *) noexcept {
  commit_stored_shortcuts();
}

} // namespace

void register_preference_store() noexcept {
  if ((ImGui::GetCurrentContext() == nullptr) ||
      (ImGui::FindSettingsHandler(kSectionType) != nullptr)) {
    return;
  }
  ImGuiSettingsHandler handler{};
  handler.TypeName = kSectionType;
  handler.TypeHash = ImHashStr(kSectionType);
  handler.ReadInitFn = &read_init;
  handler.ReadOpenFn = &read_open;
  handler.ReadLineFn = &read_line;
  handler.ApplyAllFn = &apply_all;
  handler.WriteAllFn = &write_all;
  ImGui::AddSettingsHandler(&handler);
}

void apply_stored_window_geometry() noexcept {
  if (!g_geometryPending) {
    return;
  }
  g_geometryPending = false;
  static_cast<void>(core::platform_apply_window_geometry(g_storedGeometry));
}

std::size_t editor_preferences_section(char *out,
                                       std::size_t capacity) noexcept {
  ImGuiSettingsHandler *handler = ImGui::FindSettingsHandler(kSectionType);
  if ((handler == nullptr) || (out == nullptr) || (capacity == 0U)) {
    return 0U;
  }
  ImGuiTextBuffer buffer;
  handler->WriteAllFn(ImGui::GetCurrentContext(), handler, &buffer);
  const std::size_t size = static_cast<std::size_t>(buffer.size());
  if (size + 1U > capacity) {
    return 0U;
  }
  std::memcpy(out, buffer.c_str(), size + 1U);
  return size;
}

} // namespace engine::editor
