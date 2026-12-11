// Implements the editor preferences declared in editor_preferences.h: an
// ImGui settings section named [EnginePreferences][Editor] holding one
// key=value line per preference, the main window's geometry restored from
// it, and the window that edits them.

#include "editor_preferences.h"

#include "editor_autosave.h"
#include "editor_facet_controls.h"
#include "editor_panels_diagnostics.h"

#include "editor_scene_query.h"
#include "editor_session.h"
#include "editor_shortcuts.h"
#include "editor_theme.h"
#include "editor_window_frame.h"

#include <algorithm>
#include <cctype>
#include <charconv>
#include <cmath>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <iterator>
#include <system_error>

#include "engine/core/cvar.h"
#include "engine/core/logging.h"
#include "engine/core/platform.h"
#include "engine/core/text_parse.h"
#include "imgui.h"
#include "imgui_internal.h"

namespace engine::editor {

namespace {

constexpr const char *kCjkFontCvar = "editor.cjk_font";
constexpr const char *kShowPreferencesCvar = "editor.show_preferences";
constexpr const char *kSectionType = "EnginePreferences";
constexpr const char *kCjkFontKey = "CjkFont=";
constexpr const char *kWindowSizeKey = "WindowSize=";
constexpr const char *kWindowMaximizedKey = "WindowMaximized=";
/// A rebound shortcut: Shortcut.<action id>=<chord>, one line per action
/// whose chords differ from the default.
constexpr const char *kShortcutKey = "Shortcut.";
/// Which axes the move and rotate handles follow: World or Local.
constexpr const char *kGizmoSpaceKey = "GizmoSpace=";
/// Whether the Scene view draws its reference grid: 1 or 0.
constexpr const char *kShowGridKey = "ShowGrid=";
/// Whether the stats overlay (r_showStats) is shown: 1 or 0.
constexpr const char *kShowStatsKey = "ShowStats=";
/// The Scene camera's fly speed in metres per second.
constexpr const char *kCameraSpeedKey = "CameraSpeed=";
/// The Scene view's icon size, a multiple of the UI scale's.
constexpr const char *kIconScaleKey = "IconScale=";
/// Minutes between autosaves of an unsaved scene; 0 is off.
constexpr const char *kAutosaveMinutesKey = "AutosaveMinutes=";

/// The geometry the layout file stored, and whether it waits to be
/// applied.
core::WindowGeometry g_storedGeometry{};
bool g_geometryPending = false;

char g_loadedCjkFont[512] = {};
/// The path being edited in the window, seeded from the cvar when the
/// window opens.
char g_fontDraft[512] = {};
bool g_draftSeeded = false;

void *read_open(ImGuiContext *, ImGuiSettingsHandler *,
                const char *name) noexcept {
  // One section; any non-null entry token lets ImGui route its lines here.
  return (std::strcmp(name, "Editor") == 0) ? static_cast<void *>(&g_fontDraft)
                                            : nullptr;
}

/// Before the layout file is read: nothing staged yet.
void read_init(ImGuiContext *, ImGuiSettingsHandler *) noexcept {
  begin_stored_shortcuts();
}

/// After it is read: the stored bindings apply together, so their
/// conflicts are judged on the final table (see commit_stored_shortcuts).
void apply_all(ImGuiContext *, ImGuiSettingsHandler *) noexcept {
  commit_stored_shortcuts();
}

/// Reads a stored positive number: the whole token, no leading space, no
/// overflow, finite and above zero.
bool parse_positive_float(const char *value, float *out) noexcept {
  float parsed = 0.0F;
  if (!core::parse_float_token(value, &parsed) || (parsed <= 0.0F)) {
    return false;
  }
  *out = parsed;
  return true;
}

void read_line(ImGuiContext *, ImGuiSettingsHandler *, void *,
               const char *line) noexcept {
  const std::size_t shortcutKeyLength = std::strlen(kShortcutKey);
  if (std::strncmp(line, kShortcutKey, shortcutKeyLength) == 0) {
    const char *id = line + shortcutKeyLength;
    const char *equals = std::strchr(id, '=');
    char idBuffer[64] = {};
    const std::size_t idLength =
        (equals != nullptr) ? static_cast<std::size_t>(equals - id) : 0U;
    if ((idLength == 0U) || (idLength >= sizeof(idBuffer))) {
      core::log_message(core::LogLevel::Warning, "editor",
                        "stored shortcut line without an action id ignored");
      return;
    }
    std::memcpy(idBuffer, id, idLength);
    static_cast<void>(stage_stored_shortcut(idBuffer, equals + 1));
    return;
  }
  const std::size_t spaceKeyLength = std::strlen(kGizmoSpaceKey);
  if (std::strncmp(line, kGizmoSpaceKey, spaceKeyLength) == 0) {
    const char *value = line + spaceKeyLength;
    if (std::strcmp(value, "World") == 0) {
      editor_session().gizmoWorldSpace = true;
    } else if (std::strcmp(value, "Local") == 0) {
      editor_session().gizmoWorldSpace = false;
    } else {
      core::log_message(core::LogLevel::Warning, "editor",
                        "stored GizmoSpace is neither World nor Local; "
                        "ignored");
    }
    return;
  }
  const std::size_t speedKeyLength = std::strlen(kCameraSpeedKey);
  if (std::strncmp(line, kCameraSpeedKey, speedKeyLength) == 0) {
    float speed = 0.0F;
    if (parse_positive_float(line + speedKeyLength, &speed)) {
      editor_session().editorCamera.flySpeed = std::clamp(
          speed, EditorCamera::kMinFlySpeed, EditorCamera::kMaxFlySpeed);
    } else {
      core::log_message(core::LogLevel::Warning, "editor",
                        "stored CameraSpeed is not a positive number; "
                        "ignored");
    }
    return;
  }
  const std::size_t iconKeyLength = std::strlen(kIconScaleKey);
  if (std::strncmp(line, kIconScaleKey, iconKeyLength) == 0) {
    float scale = 0.0F;
    if (parse_positive_float(line + iconKeyLength, &scale)) {
      editor_session().iconScale =
          std::clamp(scale, kMinSceneIconScale, kMaxSceneIconScale);
    } else {
      core::log_message(core::LogLevel::Warning, "editor",
                        "stored IconScale is not a positive number; "
                        "ignored");
    }
    return;
  }
  const std::size_t autosaveKeyLength = std::strlen(kAutosaveMinutesKey);
  if (std::strncmp(line, kAutosaveMinutesKey, autosaveKeyLength) == 0) {
    const char *value = line + autosaveKeyLength;
    const char *valueEnd = value + std::strlen(value);
    int minutes = 0;
    const std::from_chars_result parsed =
        std::from_chars(value, valueEnd, minutes);
    if ((parsed.ec == std::errc{}) && (parsed.ptr == valueEnd) &&
        (minutes >= 0) && (minutes <= kMaxAutosaveMinutes)) {
      set_autosave_minutes(minutes);
    } else {
      core::log_message(core::LogLevel::Warning, "editor",
                        "stored AutosaveMinutes is not 0 to 60; ignored");
    }
    return;
  }
  const std::size_t statsKeyLength = std::strlen(kShowStatsKey);
  if (std::strncmp(line, kShowStatsKey, statsKeyLength) == 0) {
    const char *value = line + statsKeyLength;
    if ((value[0] == '0' || value[0] == '1') && (value[1] == '\0')) {
      static_cast<void>(core::cvar_set_bool(kShowStatsCvar, value[0] == '1'));
    } else {
      core::log_message(core::LogLevel::Warning, "editor",
                        "stored ShowStats is neither 0 nor 1; ignored");
    }
    return;
  }
  const std::size_t gridKeyLength = std::strlen(kShowGridKey);
  if (std::strncmp(line, kShowGridKey, gridKeyLength) == 0) {
    const char *value = line + gridKeyLength;
    if ((value[0] == '0' || value[0] == '1') && (value[1] == '\0')) {
      editor_session().showGrid = value[0] == '1';
    } else {
      core::log_message(core::LogLevel::Warning, "editor",
                        "stored ShowGrid is neither 0 nor 1; ignored");
    }
    return;
  }
  const std::size_t keyLength = std::strlen(kCjkFontKey);
  if (std::strncmp(line, kCjkFontKey, keyLength) == 0) {
    static_cast<void>(core::cvar_set_string(kCjkFontCvar, line + keyLength));
    return;
  }
  const std::size_t sizeKeyLength = std::strlen(kWindowSizeKey);
  const std::size_t maximizedKeyLength = std::strlen(kWindowMaximizedKey);
  const char *const end = line + std::strlen(line);
  if (std::strncmp(line, kWindowSizeKey, sizeKeyLength) == 0) {
    // WindowSize=<width>x<height>, both positive, nothing after.
    int width = 0;
    int height = 0;
    const std::from_chars_result w =
        std::from_chars(line + sizeKeyLength, end, width);
    if ((w.ec != std::errc{}) || (w.ptr == end) || (*w.ptr != 'x')) {
      return;
    }
    const std::from_chars_result h = std::from_chars(w.ptr + 1, end, height);
    if ((h.ec == std::errc{}) && (h.ptr == end) && (width > 0) &&
        (height > 0)) {
      g_storedGeometry.width = width;
      g_storedGeometry.height = height;
      g_geometryPending = true;
    }
  } else if (std::strncmp(line, kWindowMaximizedKey, maximizedKeyLength) == 0) {
    int maximized = 0;
    const std::from_chars_result m =
        std::from_chars(line + maximizedKeyLength, end, maximized);
    if ((m.ec == std::errc{}) && (m.ptr == end)) {
      g_storedGeometry.maximized = (maximized != 0);
    }
  }
}

void write_all(ImGuiContext *, ImGuiSettingsHandler *handler,
               ImGuiTextBuffer *buffer) noexcept {
  buffer->appendf("[%s][Editor]\n", handler->TypeName);
  buffer->appendf("%s%s\n", kCjkFontKey,
                  core::cvar_get_string(kCjkFontCvar, ""));
  // The live window's geometry; without a window (a headless run) the one
  // that was read is carried through, so such a run never forgets it.
  core::WindowGeometry geometry{};
  if (!core::platform_window_geometry(&geometry) || (geometry.width <= 0) ||
      (geometry.height <= 0)) {
    geometry = g_storedGeometry;
  }
  if ((geometry.width > 0) && (geometry.height > 0)) {
    buffer->appendf("%s%dx%d\n", kWindowSizeKey, geometry.width,
                    geometry.height);
    buffer->appendf("%s%d\n", kWindowMaximizedKey, geometry.maximized ? 1 : 0);
  }
  buffer->appendf("%s%s\n", kGizmoSpaceKey,
                  editor_session().gizmoWorldSpace ? "World" : "Local");
  buffer->appendf("%s%d\n", kShowGridKey, editor_session().showGrid ? 1 : 0);
  buffer->appendf("%s%d\n", kShowStatsKey,
                  core::cvar_get_bool(kShowStatsCvar, false) ? 1 : 0);
  buffer->appendf("%s%.9g\n", kCameraSpeedKey,
                  static_cast<double>(editor_session().editorCamera.flySpeed));
  buffer->appendf("%s%.9g\n", kIconScaleKey,
                  static_cast<double>(editor_session().iconScale));
  buffer->appendf("%s%d\n", kAutosaveMinutesKey, autosave_minutes());
  for (std::size_t i = 0U; i < editor_shortcut_count(); ++i) {
    const EditorShortcut &row = editor_shortcut_at(i);
    char chord[40] = {};
    if (editor_action_rebound(row.action) &&
        format_key_chord(row.chord, chord, sizeof(chord))) {
      buffer->appendf("%s%s=%s\n", kShortcutKey, row.id, chord);
    }
  }
  buffer->append("\n");
}

/// The key a capture takes: the first keyboard key other than a modifier
/// pressed this frame, or ImGuiKey_None. Mouse buttons and gamepad keys
/// never bind.
ImGuiKey captured_key() noexcept {
  for (int k = ImGuiKey_NamedKey_BEGIN; k < ImGuiKey_GamepadStart; ++k) {
    const ImGuiKey key = static_cast<ImGuiKey>(k);
    const bool modifier =
        (key == ImGuiKey_LeftCtrl) || (key == ImGuiKey_RightCtrl) ||
        (key == ImGuiKey_LeftShift) || (key == ImGuiKey_RightShift) ||
        (key == ImGuiKey_LeftAlt) || (key == ImGuiKey_RightAlt) ||
        (key == ImGuiKey_LeftSuper) || (key == ImGuiKey_RightSuper);
    if (!modifier && ImGui::IsKeyPressed(key, false)) {
      return key;
    }
  }
  return ImGuiKey_None;
}

/// Ends a chord capture the window no longer has focus for, or binds the
/// chord just pressed; a chord another action holds, or a key that cannot
/// be bound, is refused and named in `refusal`.
void take_captured_chord(char *refusal, std::size_t size) noexcept {
  const EditorAction capturing = shortcut_capture_target();
  if (capturing == EditorAction::Count) {
    return;
  }
  if (!ImGui::IsWindowFocused(ImGuiFocusedFlags_RootAndChildWindows)) {
    end_shortcut_capture();
    return;
  }
  const ImGuiKey key = captured_key();
  if (key == ImGuiKey_None) {
    return;
  }
  if (key != ImGuiKey_Escape) {
    const ImGuiKeyChord chord =
        static_cast<ImGuiKeyChord>(ImGui::GetIO().KeyMods) | key;
    EditorAction conflict = EditorAction::Count;
    if (rebind_editor_action(capturing, chord, &conflict)) {
      refusal[0] = '\0';
      ImGui::MarkIniSettingsDirty();
    } else if (conflict != EditorAction::Count) {
      std::snprintf(refusal, size, "That chord is %s's.",
                    editor_shortcut(conflict).label);
    } else {
      std::snprintf(refusal, size, "That key cannot be bound.");
    }
  }
  end_shortcut_capture();
}

/// One action's row: its label, and its chord as a button that starts or
/// ends a capture, with Remove Shortcut on its context menu.
void draw_shortcut_row(const EditorShortcut &row, char *refusal) noexcept {
  ImGui::TableNextRow();
  ImGui::TableNextColumn();
  ImGui::AlignTextToFramePadding();
  ImGui::TextUnformatted(row.label);
  ImGui::TableNextColumn();
  ImGui::PushID(row.id);
  const bool capturing = shortcut_capture_target() == row.action;
  const char *shown =
      capturing ? "Press a chord..." : editor_shortcut_text(row.action);
  if (ImGui::Button((shown[0] != '\0') ? shown : "(none)")) {
    if (capturing) {
      end_shortcut_capture();
    } else {
      begin_shortcut_capture(row.action);
    }
    refusal[0] = '\0';
  }
  if (ImGui::BeginPopupContextItem("binding_menu")) {
    if (ImGui::MenuItem("Remove Shortcut", nullptr, false, row.chord != 0) &&
        rebind_editor_action(row.action, 0, nullptr)) {
      ImGui::MarkIniSettingsDirty();
    }
    ImGui::EndPopup();
  }
  ImGui::PopID();
}

/// The Shortcuts section: every action's chord, rebound by clicking it and
/// pressing the new one, or removed from its context menu. Escape,
/// clicking it again or leaving the window cancels, so a capture never
/// outlives the window's focus and swallows keys meant elsewhere. A chord
/// another action holds is refused and named.
void draw_shortcut_bindings() noexcept {
  static char s_refusal[128] = {};
  take_captured_chord(s_refusal, sizeof(s_refusal));
  begin_card();
  if (ImGui::BeginTable("shortcuts", 2,
                        ImGuiTableFlags_RowBg |
                            ImGuiTableFlags_SizingFixedFit)) {
    for (std::size_t i = 0U; i < editor_shortcut_count(); ++i) {
      draw_shortcut_row(editor_shortcut_at(i), s_refusal);
    }
    ImGui::EndTable();
  }
  if (s_refusal[0] != '\0') {
    ImGui::TextColored(theme_tone_color(ThemeTone::Danger), "%s", s_refusal);
  }
  if (ImGui::Button("Restore defaults")) {
    reset_editor_shortcuts();
    ImGui::MarkIniSettingsDirty();
  }
  end_card();
}

/// A theme as a card with a small picture of the editor in its colours,
/// outlined in the accent while it is the theme in use; true on a click.
bool theme_card(const char *label, EditorTheme theme, float width) noexcept {
  const ThemeTokens &shown = theme_tokens(theme);
  const ThemeTokens &now = current_theme_tokens();
  const float pad = editor_px(8.0F);
  const float pictureHeight = std::round((width - (pad * 2.0F)) * 0.5F);
  const float height = pad + pictureHeight + editor_px(6.0F) +
                       ImGui::GetFontSize() + pad;
  const ImVec2 min = ImGui::GetCursorScreenPos();
  const bool clicked = ImGui::InvisibleButton(label, ImVec2(width, height));
  const bool selected = current_editor_theme() == theme;
  ImDrawList *list = ImGui::GetWindowDrawList();
  const ImVec2 max(min.x + width, min.y + height);
  const float rounding = editor_px(10.0F);
  list->AddRectFilled(min, max,
                      theme_color_u32(ImGui::IsItemHovered() ? now.hover
                                                             : now.raised),
                      rounding);
  list->AddRect(min, max,
                theme_color_u32(selected ? current_accent_colors().base
                                         : now.hairline),
                rounding, 0, selected ? editor_px(2.0F) : editor_px(1.0F));
  // The picture: the canvas, the two side panels and the view between.
  const ImVec2 p(min.x + pad, min.y + pad);
  const float w = width - (pad * 2.0F);
  const float h = pictureHeight;
  const auto rect = [&](float x0, float y0, float x1, float y1, ThemeColor c,
                        float r) noexcept {
    list->AddRectFilled(ImVec2(p.x + (w * x0), p.y + (h * y0)),
                        ImVec2(p.x + (w * x1), p.y + (h * y1)),
                        theme_color_u32(c), r);
  };
  rect(0.0F, 0.0F, 1.0F, 1.0F, shown.canvas, editor_px(6.0F));
  rect(0.03F, 0.08F, 0.24F, 0.92F, shown.panel, editor_px(3.0F));
  rect(0.76F, 0.08F, 0.97F, 0.92F, shown.panel, editor_px(3.0F));
  rect(0.27F, 0.08F, 0.73F, 0.92F, accent_colors(current_editor_accent(), theme).base,
       editor_px(3.0F));
  rect(0.06F, 0.2F, 0.2F, 0.28F, shown.text, 0.0F);
  const ImVec2 text = ImGui::CalcTextSize(label);
  list->AddText(ImVec2(min.x + ((width - text.x) * 0.5F),
                       p.y + h + editor_px(6.0F)),
                theme_color_u32(now.text), label);
  ImGui::LogText(" %s", label);
  return clicked;
}

/// The Appearance page: the theme as cards, then the window frame and the
/// accent. Each sets its cvar, and the style repaints on the next frame
/// (refresh_editor_theme), which also keeps the choice in the layout file.
void draw_appearance() noexcept {
  const EditorTheme theme = current_editor_theme();
  const float gap = editor_px(10.0F);
  const float cardWidth =
      std::min(editor_px(220.0F), (ImGui::GetContentRegionAvail().x - gap) * 0.5F);
  if (theme_card("Dark", EditorTheme::Dark, cardWidth)) {
    static_cast<void>(core::cvar_set_string(
        "editor.theme", editor_theme_name(EditorTheme::Dark)));
  }
  ImGui::SameLine(0.0F, gap);
  if (theme_card("Light", EditorTheme::Light, cardWidth)) {
    static_cast<void>(core::cvar_set_string(
        "editor.theme", editor_theme_name(EditorTheme::Light)));
  }
  ImGui::Dummy(ImVec2(0.0F, editor_px(4.0F)));
  begin_card();
  draw_window_frame_preference();
  constexpr const char *kAccentLabels[kEditorAccentCount] = {"Iris", "Ocean",
                                                             "Jade", "Ember"};
  begin_property("Accent");
  const float swatch = ImGui::GetFrameHeight();
  for (std::uint8_t i = 0U; i < kEditorAccentCount; ++i) {
    const auto accent = static_cast<EditorAccent>(i);
    if (i > 0U) {
      ImGui::SameLine();
    }
    ImGui::PushID(i);
    if (ImGui::ColorButton(
            kAccentLabels[i],
            theme_color_vec4(accent_colors(accent, theme).base),
            ImGuiColorEditFlags_NoTooltip | ImGuiColorEditFlags_NoDragDrop,
            ImVec2(swatch, swatch))) {
      static_cast<void>(
          core::cvar_set_string("editor.accent", editor_accent_name(accent)));
    }
    ImGui::SetItemTooltip("%s", kAccentLabels[i]);
    if (accent == current_editor_accent()) {
      // The chosen swatch carries a ring in the text colour, outside its
      // edge so the swatch itself stays the accent.
      const float ring = editor_px(2.0F);
      ImGui::GetWindowDrawList()->AddRect(
          ImVec2(ImGui::GetItemRectMin().x - ring,
                 ImGui::GetItemRectMin().y - ring),
          ImVec2(ImGui::GetItemRectMax().x + ring,
                 ImGui::GetItemRectMax().y + ring),
          ImGui::GetColorU32(ImGuiCol_Text),
          ImGui::GetStyle().FrameRounding + ring, 0, editor_px(1.5F));
    }
    ImGui::PopID();
  }
  end_property();
  end_card();
}

/// The Font page: the CJK face in use, and the file to use next time.
void draw_font_section() noexcept {
  begin_card();
  ImGui::TextWrapped("In use for Chinese and Japanese text: %s",
                     (g_loadedCjkFont[0] != '\0') ? g_loadedCjkFont : "none");
  begin_property("Font file");
  ImGui::InputTextWithHint(kPropertyValueId, "empty uses the bundled face",
                           g_fontDraft, sizeof(g_fontDraft));
  if (ImGui::IsItemHovered()) {
    ImGui::SetTooltip("A .ttf, .ttc or .otf file with the characters "
                      "your project uses");
  }
  end_property();
  if (ImGui::Button("Apply")) {
    static_cast<void>(core::cvar_set_string(kCjkFontCvar, g_fontDraft));
    ImGui::MarkIniSettingsDirty();
  }
  ImGui::SameLine();
  if (ImGui::Button("Use bundled")) {
    g_fontDraft[0] = '\0';
    static_cast<void>(core::cvar_set_string(kCjkFontCvar, ""));
    ImGui::MarkIniSettingsDirty();
  }
  ImGui::TextDisabled("Takes effect the next time the editor starts.");
  end_card();
}

/// The Scene View page: the size of the light and camera icons.
void draw_scene_view_section() noexcept {
  begin_card();
  begin_property("Icon Size");
  if (ImGui::SliderFloat(kPropertyValueId, &editor_session().iconScale,
                         kMinSceneIconScale, kMaxSceneIconScale, "%.2fx",
                         ImGuiSliderFlags_AlwaysClamp)) {
    ImGui::MarkIniSettingsDirty();
  }
  if (ImGui::IsItemHovered()) {
    ImGui::SetTooltip("Size of the light and camera icons in the Scene "
                      "view, which are picked within what they draw");
  }
  end_property();
  end_card();
}

/// The Autosave page: how often an unsaved scene is copied aside.
void draw_autosave_section() noexcept {
  begin_card();
  int minutes = autosave_minutes();
  begin_property("Every");
  if (ImGui::SliderInt(kPropertyValueId, &minutes, 0, kMaxAutosaveMinutes,
                       (minutes == 0) ? "off" : "%d min",
                       ImGuiSliderFlags_AlwaysClamp)) {
    set_autosave_minutes(minutes);
    ImGui::MarkIniSettingsDirty();
  }
  if (ImGui::IsItemHovered()) {
    ImGui::SetTooltip("How often an unsaved scene is copied to the "
                      "project's data folder, never over its file. After "
                      "a crash the next launch offers the copy.");
  }
  end_property();
  end_card();
}

/// One page of the Preferences window.
struct PreferencesPage final {
  const char *label;
  Symbol symbol;
  void (*draw)() noexcept;
};

constexpr PreferencesPage kPages[] = {
    {"Appearance", Symbol::Eye, &draw_appearance},
    {"Font", Symbol::Book, &draw_font_section},
    {"Scene View", Symbol::Camera, &draw_scene_view_section},
    {"Autosave", Symbol::Clock, &draw_autosave_section},
    {"Keyboard", Symbol::Terminal, &draw_shortcut_bindings},
};
constexpr std::size_t kPageCount = std::size(kPages);
constexpr std::size_t kKeyboardPage = 4U;

/// The page shown, kept while the editor runs.
std::size_t g_page = 0U;

/// The pages down the window's left side, the shown one on the accent
/// pill, as macOS's System Settings lists its panes.
void draw_pages_nav() noexcept {
  ImGui::BeginChild("##preferences_pages", ImVec2(editor_px(180.0F), 0.0F));
  const float glyph = ImGui::GetFontSize();
  const int pad = label_pad_spaces(editor_px(6.0F) + glyph + editor_px(8.0F));
  // Room above the first row, so its pill is not cut by the child's edge.
  ImGui::Dummy(ImVec2(0.0F, editor_px(2.0F)));
  begin_rows();
  for (std::size_t i = 0U; i < kPageCount; ++i) {
    const bool selected = i == g_page;
    // The page's name is its id, whatever padding clears its symbol.
    char label[96] = {};
    std::snprintf(label, sizeof(label), "%*s%s###page_%s", pad, "",
                  kPages[i].label, kPages[i].label);
    if (selected) {
      ImGui::PushStyleColor(ImGuiCol_Text,
                            theme_color_vec4(current_accent_colors().onBase));
    }
    if (ImGui::Selectable(label, selected,
                          ImGuiSelectableFlags_None,
                          ImVec2(0.0F, ImGui::GetFrameHeight()))) {
      g_page = i;
    }
    if (selected) {
      ImGui::PopStyleColor();
    }
    row_pill(selected);
    const ImVec2 min = ImGui::GetItemRectMin();
    draw_symbol(ImGui::GetWindowDrawList(), kPages[i].symbol,
                ImVec2(min.x + editor_px(6.0F),
                       min.y + ((ImGui::GetItemRectSize().y - glyph) * 0.5F)),
                glyph, row_ink(selected, current_theme_tokens().icon));
  }
  end_rows();
  ImGui::EndChild();
}

/// The shown page: its title, then its body. A shortcut capture never
/// outlives the Keyboard page it was started from.
void draw_current_page() noexcept {
  if (g_page != kKeyboardPage) {
    end_shortcut_capture();
  }
  ImGui::BeginChild("##preferences_page");
  push_title_font(1.4F);
  ImGui::TextUnformatted(kPages[g_page].label);
  pop_title_font();
  ImGui::Dummy(ImVec2(0.0F, editor_px(6.0F)));
  kPages[g_page].draw();
  ImGui::EndChild();
}

} // namespace

void register_editor_preferences() noexcept {
  static_cast<void>(core::cvar_register_string(
      kCjkFontCvar, "",
      "Font file for Chinese and Japanese text in the editor; empty uses the "
      "bundled Noto Sans SC. Set from Edit > Preferences"));
  static_cast<void>(
      core::cvar_register_bool(kShowPreferencesCvar, false,
                               "Toggle the Preferences window (Edit menu)"));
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

void set_loaded_cjk_font(const char *path) noexcept {
  std::snprintf(g_loadedCjkFont, sizeof(g_loadedCjkFont), "%s",
                (path != nullptr) ? path : "");
}

void draw_editor_preferences_panel() noexcept {
  if (!core::cvar_get_bool(kShowPreferencesCvar, false)) {
    g_draftSeeded = false;
    end_shortcut_capture();
    return;
  }
  if (!g_draftSeeded) {
    std::snprintf(g_fontDraft, sizeof(g_fontDraft), "%s",
                  core::cvar_get_string(kCjkFontCvar, ""));
    g_draftSeeded = true;
  }
  bool open = true;
  ImGui::SetNextWindowSize(ImVec2(editor_px(760.0F), editor_px(520.0F)),
                           ImGuiCond_FirstUseEver);
  if (ImGui::Begin("Preferences", &open)) {
    draw_pages_nav();
    ImGui::SameLine(0.0F, editor_px(16.0F));
    draw_current_page();
  } else {
    end_shortcut_capture(); // collapsed
  }
  ImGui::End();
  if (!open) {
    static_cast<void>(core::cvar_set_bool(kShowPreferencesCvar, false));
  }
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
