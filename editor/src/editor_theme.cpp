// Implements Facet's theme (editor_theme.h): the dark and light token
// tables, the accent derivation, the mapping onto every ImGui colour slot,
// and the editor.theme / editor.accent preference that repaints the style
// when it changes.

#include "editor_theme.h"

#include <cmath>
#include <cstdio>
#include <cstring>
#include <initializer_list>

#include "engine/core/cvar.h"
#include "engine/core/logging.h"
#include "engine/core/string_util.h"
#include "imgui_internal.h"

namespace engine::editor {

namespace {

constexpr const char *kThemeCvar = "editor.theme";
constexpr const char *kAccentCvar = "editor.accent";
constexpr const char *kSectionType = "EngineAppearance";
constexpr const char *kThemeKey = "Theme=";
constexpr const char *kAccentKey = "Accent=";

// Each value is checked by engine_unit_editor_theme: text tokens at 4.5:1
// and graphic tokens at 3:1 on canvas, panel, raised, control and hover.
// What is drawn on glass reads as well over a black and over a white
// scene, so glass can be no clearer than it is.
constexpr ThemeTokens kDark{
    .canvas = 0x0E0F11FFU,
    .panel = 0x17181BFFU,
    .raised = 0x1F2024FFU,
    .control = 0x26272CFFU,
    .hover = 0x2C2D33FFU,
    .segmentOn = 0x3A3B42FFU,
    .hairline = 0xFFFFFF12U,
    .hairlineStrong = 0xFFFFFF1CU,
    .track = 0x35363CFFU,
    .text = 0xECECEFFFU,
    .textSecondary = 0xA3A4ABFFU,
    .textTertiary = 0x95969EFFU,
    .icon = 0xB4B5BCFFU,
    .glass = 0x17181CEEU,
    .glassBorder = 0xFFFFFF1FU,
    .success = 0x3DD68CFFU,
    .warning = 0xF5B83DFFU,
    .danger = 0xFF6B5EFFU,
    .successText = 0x3DD68CFFU,
    .warningText = 0xF5B83DFFU,
    .dangerText = 0xFF6B5EFFU,
    .axisX = 0xFF6B5EFFU,
    .axisY = 0x5BD67AFFU,
    .axisZ = 0x5B9BFFFFU,
    .folder = 0xE7B24AFFU,
    .script = 0x4FC9C0FFU,
    .prefab = 0x6FA8FFFFU,
    .audio = 0x5BD68CFFU,
};

constexpr ThemeTokens kLight{
    .canvas = 0xE3E3E8FFU,
    .panel = 0xF6F6F8FFU,
    .raised = 0xFFFFFFFFU,
    .control = 0xEEEEF2FFU,
    .hover = 0xE6E6EBFFU,
    .segmentOn = 0xFFFFFFFFU,
    .hairline = 0x00000014U,
    .hairlineStrong = 0x0000001FU,
    .track = 0xD5D5DBFFU,
    .text = 0x1A1A1EFFU,
    .textSecondary = 0x4B4C54FFU,
    .textTertiary = 0x626369FFU,
    .icon = 0x4A4B52FFU,
    .glass = 0xFAFAFCEEU,
    .glassBorder = 0xFFFFFFBFU,
    .success = 0x188A4EFFU,
    .warning = 0xA36B05FFU,
    .danger = 0xD93A2FFFU,
    .successText = 0x156B3AFFU,
    .warningText = 0x8A5A00FFU,
    .dangerText = 0xB42318FFU,
    .axisX = 0xB42A25FFU,
    .axisY = 0x1E7434FFU,
    .axisZ = 0x2A62C4FFU,
    .folder = 0x9C6B0EFFU,
    .script = 0x0F8A80FFU,
    .prefab = 0x2F6FDBFFU,
    .audio = 0x198A4EFFU,
};

/// The accents' base colours, in EditorAccent order.
constexpr ThemeColor kAccentBase[kEditorAccentCount] = {
    0x5B57E8FFU, // Iris
    0x2F6FDBFFU, // Ocean
    0x0F7F66FFU, // Jade
    0xC2521FFFU, // Ember
};
constexpr const char *kAccentNames[kEditorAccentCount] = {"iris", "ocean",
                                                          "jade", "ember"};

/// The theme and accent the style was last painted with.
struct Applied final {
  EditorTheme theme = EditorTheme::Dark;
  EditorAccent accent = EditorAccent::Iris;
};
Applied g_applied{};

/// The last unknown name logged per cvar, so a bad value is reported once
/// rather than every frame.
char g_rejectedTheme[32] = {};
char g_rejectedAccent[32] = {};

constexpr std::uint8_t channel(ThemeColor color, unsigned shift) noexcept {
  return static_cast<std::uint8_t>((color >> shift) & 0xFFU);
}

constexpr ThemeColor with_alpha(ThemeColor color, std::uint8_t alpha) noexcept {
  return (color & 0xFFFFFF00U) | alpha;
}

/// Moves each colour channel toward `target` by `amount`, rounded; alpha
/// stays opaque.
ThemeColor mix_toward(ThemeColor color, std::uint8_t target,
                      float amount) noexcept {
  ThemeColor out = 0xFFU;
  for (const unsigned shift : {24U, 16U, 8U}) {
    const float c = static_cast<float>(channel(color, shift));
    const float mixed = c + ((static_cast<float>(target) - c) * amount);
    const auto rounded = static_cast<ThemeColor>(std::lround(mixed));
    out |= (rounded & 0xFFU) << shift;
  }
  return out;
}

float linear_channel(std::uint8_t value) noexcept {
  const float c = static_cast<float>(value) / 255.0F;
  return (c <= 0.04045F) ? (c / 12.92F)
                         : std::pow((c + 0.055F) / 1.055F, 2.4F);
}

float relative_luminance(ThemeColor color) noexcept {
  return (0.2126F * linear_channel(channel(color, 24U))) +
         (0.7152F * linear_channel(channel(color, 16U))) +
         (0.0722F * linear_channel(channel(color, 8U)));
}

/// Reads a cvar's name with `parse`; an unknown one is logged once (per
/// distinct value) and leaves *out as it was.
template <typename T, typename Parse>
void read_choice(const char *cvar, Parse parse, char *rejected,
                 std::size_t rejectedSize, T *out) noexcept {
  const char *value = core::cvar_get_string(cvar, "");
  if (parse(value, out)) {
    rejected[0] = '\0';
    return;
  }
  if (std::strncmp(rejected, value, rejectedSize) == 0) {
    return;
  }
  core::copy_string(rejected, rejectedSize, value);
  char message[128] = {};
  std::snprintf(message, sizeof(message), "%s is not a known name: '%s'; kept",
                cvar, value);
  core::log_message(core::LogLevel::Warning, "editor", message);
}

void *read_open(ImGuiContext *, ImGuiSettingsHandler *,
                const char *name) noexcept {
  // One entry; any non-null token routes its lines to read_line.
  return (std::strcmp(name, "Editor") == 0) ? static_cast<void *>(&g_applied)
                                            : nullptr;
}

void read_line(ImGuiContext *, ImGuiSettingsHandler *, void *,
               const char *line) noexcept {
  const std::size_t themeLength = std::strlen(kThemeKey);
  const std::size_t accentLength = std::strlen(kAccentKey);
  if (std::strncmp(line, kThemeKey, themeLength) == 0) {
    EditorTheme theme{};
    if (parse_editor_theme(line + themeLength, &theme)) {
      static_cast<void>(
          core::cvar_set_string(kThemeCvar, editor_theme_name(theme)));
    } else {
      core::log_message(core::LogLevel::Warning, "editor",
                        "stored Theme is neither dark nor light; ignored");
    }
  } else if (std::strncmp(line, kAccentKey, accentLength) == 0) {
    EditorAccent accent{};
    if (parse_editor_accent(line + accentLength, &accent)) {
      static_cast<void>(
          core::cvar_set_string(kAccentCvar, editor_accent_name(accent)));
    } else {
      core::log_message(core::LogLevel::Warning, "editor",
                        "stored Accent is not a known accent; ignored");
    }
  }
}

void write_all(ImGuiContext *, ImGuiSettingsHandler *handler,
               ImGuiTextBuffer *buffer) noexcept {
  // The cvars, read the way the refresh reads them, so an unknown value
  // typed at the console is never written back.
  EditorTheme theme = g_applied.theme;
  EditorAccent accent = g_applied.accent;
  static_cast<void>(
      parse_editor_theme(core::cvar_get_string(kThemeCvar, ""), &theme));
  static_cast<void>(
      parse_editor_accent(core::cvar_get_string(kAccentCvar, ""), &accent));
  buffer->appendf("[%s][Editor]\n", handler->TypeName);
  buffer->appendf("%s%s\n", kThemeKey, editor_theme_name(theme));
  buffer->appendf("%s%s\n\n", kAccentKey, editor_accent_name(accent));
}

} // namespace

const ThemeTokens &theme_tokens(EditorTheme theme) noexcept {
  return (theme == EditorTheme::Light) ? kLight : kDark;
}

AccentColors accent_colors(EditorAccent accent, EditorTheme theme) noexcept {
  const auto index = static_cast<std::uint8_t>(accent);
  const ThemeColor base =
      kAccentBase[(index < kEditorAccentCount) ? index : 0U];
  // Lightened toward white on dark surfaces and darkened toward black on
  // light ones, by the least that keeps every accent at 4.5:1 as text.
  const bool dark = theme == EditorTheme::Dark;
  return AccentColors{
      .base = base,
      .text = dark ? mix_toward(base, 0xFFU, 0.4F)
                   : mix_toward(base, 0x00U, 0.2F),
      .soft = with_alpha(base, dark ? 0x38U : 0x24U),
      .onBase = 0xFFFFFFFFU,
  };
}

float contrast_ratio(ThemeColor a, ThemeColor b) noexcept {
  const float la = relative_luminance(a);
  const float lb = relative_luminance(b);
  const float hi = (la > lb) ? la : lb;
  const float lo = (la > lb) ? lb : la;
  return (hi + 0.05F) / (lo + 0.05F);
}

const char *editor_theme_name(EditorTheme theme) noexcept {
  return (theme == EditorTheme::Light) ? "light" : "dark";
}

const char *editor_accent_name(EditorAccent accent) noexcept {
  const auto index = static_cast<std::uint8_t>(accent);
  return kAccentNames[(index < kEditorAccentCount) ? index : 0U];
}

bool parse_editor_theme(const char *text, EditorTheme *out) noexcept {
  if ((text == nullptr) || (out == nullptr)) {
    return false;
  }
  if (core::equals_ignoring_case(text, "dark")) {
    *out = EditorTheme::Dark;
    return true;
  }
  if (core::equals_ignoring_case(text, "light")) {
    *out = EditorTheme::Light;
    return true;
  }
  return false;
}

bool parse_editor_accent(const char *text, EditorAccent *out) noexcept {
  if ((text == nullptr) || (out == nullptr)) {
    return false;
  }
  for (std::uint8_t i = 0U; i < kEditorAccentCount; ++i) {
    if (core::equals_ignoring_case(text, kAccentNames[i])) {
      *out = static_cast<EditorAccent>(i);
      return true;
    }
  }
  return false;
}

ImVec4 theme_color_vec4(ThemeColor color) noexcept {
  constexpr float kScale = 1.0F / 255.0F;
  return ImVec4(static_cast<float>(channel(color, 24U)) * kScale,
                static_cast<float>(channel(color, 16U)) * kScale,
                static_cast<float>(channel(color, 8U)) * kScale,
                static_cast<float>(channel(color, 0U)) * kScale);
}

ImU32 theme_color_u32(ThemeColor color) noexcept {
  return ImGui::GetColorU32(IM_COL32(channel(color, 24U), channel(color, 16U),
                                     channel(color, 8U), channel(color, 0U)));
}

const ThemeTokens &current_theme_tokens() noexcept {
  return theme_tokens(g_applied.theme);
}

AccentColors current_accent_colors() noexcept {
  return accent_colors(g_applied.accent, g_applied.theme);
}

namespace {

/// Sets one ImGui colour slot from a token.
void set_slot(ImGuiStyle &style, ImGuiCol slot, ThemeColor color) noexcept {
  style.Colors[slot] = theme_color_vec4(color);
}

/// Text, windows, frames, title and menu bars and scrollbars.
void paint_surfaces(ImGuiStyle &style, const ThemeTokens &t) noexcept {
  constexpr ThemeColor kClear = 0x00000000U;
  const auto set = [&style](ImGuiCol slot, ThemeColor color) noexcept {
    set_slot(style, slot, color);
  };
  set(ImGuiCol_Text, t.text);
  set(ImGuiCol_TextDisabled, t.textTertiary);
  set(ImGuiCol_WindowBg, t.panel);
  set(ImGuiCol_ChildBg, kClear);
  set(ImGuiCol_PopupBg, t.raised);
  set(ImGuiCol_Border, t.hairline);
  set(ImGuiCol_BorderShadow, kClear);
  set(ImGuiCol_FrameBg, t.control);
  set(ImGuiCol_FrameBgHovered, t.hover);
  set(ImGuiCol_FrameBgActive, t.segmentOn);
  // A docked panel's tab row is part of its card.
  set(ImGuiCol_TitleBg, t.panel);
  set(ImGuiCol_TitleBgActive, t.panel);
  set(ImGuiCol_TitleBgCollapsed, t.panel);
  set(ImGuiCol_MenuBarBg, t.canvas);
  set(ImGuiCol_ScrollbarBg, kClear);
  set(ImGuiCol_ScrollbarGrab, t.track);
  set(ImGuiCol_ScrollbarGrabHovered, t.textTertiary);
  set(ImGuiCol_ScrollbarGrabActive, t.textSecondary);
}

/// Checks, sliders, buttons, the selection, separators, resize grips, the
/// text cursor and the tabs.
void paint_controls(ImGuiStyle &style, const ThemeTokens &t,
                    const AccentColors &a) noexcept {
  constexpr ThemeColor kClear = 0x00000000U;
  const auto set = [&style](ImGuiCol slot, ThemeColor color) noexcept {
    set_slot(style, slot, color);
  };
  set(ImGuiCol_CheckMark, a.text);
  set(ImGuiCol_SliderGrab, a.base);
  set(ImGuiCol_SliderGrabActive, a.text);
  set(ImGuiCol_Button, t.control);
  set(ImGuiCol_ButtonHovered, t.hover);
  set(ImGuiCol_ButtonActive, t.segmentOn);
  // Selection is the accent, softened so selected text keeps the theme's
  // text colour.
  set(ImGuiCol_Header, a.soft);
  set(ImGuiCol_HeaderHovered, t.hover);
  set(ImGuiCol_HeaderActive, a.soft);
  set(ImGuiCol_Separator, t.hairlineStrong);
  set(ImGuiCol_SeparatorHovered, a.soft);
  set(ImGuiCol_SeparatorActive, a.base);
  set(ImGuiCol_ResizeGrip, kClear);
  set(ImGuiCol_ResizeGripHovered, a.soft);
  set(ImGuiCol_ResizeGripActive, a.base);
  set(ImGuiCol_InputTextCursor, t.text);
  // A tab is its label on the card: mark_front_tabs underlines the one in
  // front, whose fill would end short of the panel it stands for.
  set(ImGuiCol_TabHovered, t.hover);
  set(ImGuiCol_Tab, kClear);
  set(ImGuiCol_TabSelected, kClear);
  set(ImGuiCol_TabSelectedOverline, kClear);
  set(ImGuiCol_TabDimmed, kClear);
  set(ImGuiCol_TabDimmedSelected, kClear);
  set(ImGuiCol_TabDimmedSelectedOverline, kClear);
}

/// Docking, plots, tables, links, drag and drop, navigation and the
/// modal dimming.
void paint_overlays(ImGuiStyle &style, const ThemeTokens &t,
                    const AccentColors &a) noexcept {
  constexpr ThemeColor kClear = 0x00000000U;
  const auto set = [&style](ImGuiCol slot, ThemeColor color) noexcept {
    set_slot(style, slot, color);
  };
  set(ImGuiCol_DockingPreview, with_alpha(a.base, 0x73U));
  set(ImGuiCol_DockingEmptyBg, t.canvas);
  set(ImGuiCol_PlotLines, t.textSecondary);
  set(ImGuiCol_PlotLinesHovered, a.text);
  set(ImGuiCol_PlotHistogram, a.base);
  set(ImGuiCol_PlotHistogramHovered, a.text);
  set(ImGuiCol_TableHeaderBg, t.raised);
  set(ImGuiCol_TableBorderStrong, t.hairlineStrong);
  set(ImGuiCol_TableBorderLight, t.hairline);
  set(ImGuiCol_TableRowBg, kClear);
  set(ImGuiCol_TableRowBgAlt, with_alpha(t.text, 0x08U));
  set(ImGuiCol_TextLink, a.text);
  set(ImGuiCol_TextSelectedBg, a.soft);
  set(ImGuiCol_TreeLines, t.hairlineStrong);
  set(ImGuiCol_DragDropTarget, a.base);
  set(ImGuiCol_DragDropTargetBg, a.soft);
  set(ImGuiCol_UnsavedMarker, t.text);
  set(ImGuiCol_NavCursor, a.base);
  set(ImGuiCol_NavWindowingHighlight, with_alpha(t.text, 0xB3U));
  set(ImGuiCol_NavWindowingDimBg, 0x00000059U);
  set(ImGuiCol_ModalWindowDimBg, 0x00000073U);
}

} // namespace

void apply_theme_colors(ImGuiStyle &style, EditorTheme theme,
                        EditorAccent accent) noexcept {
  // A new ImGui colour slot must be given a token in one of the three
  // painters before this compiles, so no slot keeps ImGui's stock blue.
  static_assert(ImGuiCol_COUNT == 62, "map the new ImGuiCol slot to a token");
  const ThemeTokens &t = theme_tokens(theme);
  const AccentColors a = accent_colors(accent, theme);
  paint_surfaces(style, t);
  paint_controls(style, t, a);
  paint_overlays(style, t, a);
}

void apply_theme_metrics(ImGuiStyle &style) noexcept {
  // Concentric radii: a floating window or popup 10 to 12, a group 10, a
  // control 6. Spacing moves in steps of 2 and 4.
  style.WindowPadding = ImVec2(12.0F, 10.0F);
  style.WindowRounding = 10.0F;
  style.WindowBorderSize = 1.0F;
  style.WindowMenuButtonPosition = ImGuiDir_None;
  style.ChildRounding = 10.0F;
  style.ChildBorderSize = 1.0F;
  style.PopupRounding = 12.0F;
  style.PopupBorderSize = 1.0F;
  // A field or button is 23 pixels tall, as Windows sets its own, over a
  // 15 pixel line of text.
  style.FramePadding = ImVec2(8.0F, 4.0F);
  style.FrameRounding = 6.0F;
  style.FrameBorderSize = 0.0F;
  style.ItemSpacing = ImVec2(8.0F, 6.0F);
  style.ItemInnerSpacing = ImVec2(6.0F, 4.0F);
  style.CellPadding = ImVec2(6.0F, 4.0F);
  style.IndentSpacing = 16.0F;
  style.ScrollbarSize = 11.0F;
  style.ScrollbarRounding = 6.0F;
  style.GrabMinSize = 12.0F;
  style.GrabRounding = 6.0F;
  style.TabRounding = 6.0F;
  style.TabBorderSize = 0.0F;
  style.TabBarBorderSize = 0.0F;
  style.TabBarOverlineSize = 0.0F;
  // The canvas between docked panels, so each reads as a card.
  style.DockingSeparatorSize = 6.0F;
  // A titled rule between groups is a hairline, as every other rule is.
  style.SeparatorTextBorderSize = 1.0F;
  // A tab that can be closed has its own close button; the one ImGui adds
  // at the end of the row would close every tab in it.
  style.DockingNodeHasCloseButton = false;
}

void register_editor_theme() noexcept {
  static_cast<void>(core::cvar_register_string(
      kThemeCvar, "dark",
      "Editor theme: dark or light. Applies on the next frame; Edit > "
      "Preferences sets it"));
  static_cast<void>(core::cvar_register_string(
      kAccentCvar, "iris",
      "Editor accent: iris, ocean, jade or ember. Applies on the next frame"));
  if ((ImGui::GetCurrentContext() == nullptr) ||
      (ImGui::FindSettingsHandler(kSectionType) != nullptr)) {
    return;
  }
  ImGuiSettingsHandler handler{};
  handler.TypeName = kSectionType;
  handler.TypeHash = ImHashStr(kSectionType);
  handler.ReadOpenFn = &read_open;
  handler.ReadLineFn = &read_line;
  handler.WriteAllFn = &write_all;
  ImGui::AddSettingsHandler(&handler);
}

EditorTheme current_editor_theme() noexcept { return g_applied.theme; }

EditorAccent current_editor_accent() noexcept { return g_applied.accent; }

namespace {

/// Reads both cvars and paints when `force` or when either names a
/// different choice than the one last painted.
bool paint(bool force) noexcept {
  if (ImGui::GetCurrentContext() == nullptr) {
    return false;
  }
  EditorTheme theme = g_applied.theme;
  EditorAccent accent = g_applied.accent;
  read_choice(kThemeCvar, &parse_editor_theme, g_rejectedTheme,
              sizeof(g_rejectedTheme), &theme);
  read_choice(kAccentCvar, &parse_editor_accent, g_rejectedAccent,
              sizeof(g_rejectedAccent), &accent);
  if (!force && (theme == g_applied.theme) && (accent == g_applied.accent)) {
    return false;
  }
  apply_theme_colors(ImGui::GetStyle(), theme, accent);
  g_applied = Applied{theme, accent};
  return true;
}

} // namespace

void paint_editor_theme() noexcept { static_cast<void>(paint(true)); }

bool refresh_editor_theme() noexcept {
  if (!paint(false)) {
    return false;
  }
  // A change from the console or the environment is kept like one made in
  // Preferences.
  ImGui::MarkIniSettingsDirty();
  return true;
}

ImVec4 theme_tone_color(ThemeTone tone) noexcept {
  const ThemeTokens &t = theme_tokens(g_applied.theme);
  switch (tone) {
  case ThemeTone::Secondary:
    return theme_color_vec4(t.textSecondary);
  case ThemeTone::Tertiary:
    return theme_color_vec4(t.textTertiary);
  case ThemeTone::Info:
    return theme_color_vec4(
        accent_colors(g_applied.accent, g_applied.theme).text);
  case ThemeTone::Success:
    return theme_color_vec4(t.successText);
  case ThemeTone::Warning:
    return theme_color_vec4(t.warningText);
  case ThemeTone::Danger:
    return theme_color_vec4(t.dangerText);
  }
  return theme_color_vec4(t.text);
}

} // namespace engine::editor
