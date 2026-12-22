// Verifies Facet's theme (editor/src/editor_theme.h): every text token
// meets 4.5:1 and every graphic token 3:1 on each surface in both themes,
// and on the Scene view's glass over a black and a white scene; every
// accent keeps white text at 4.5:1 and its text colour at 4.5:1; theme
// and accent names round-trip and unknown ones are refused; the mapping
// paints every ImGui colour slot; the layout file keeps the choice; and a
// changed cvar repaints the style once, while an unknown name leaves it
// alone.

#include "editor_theme.h"

#include "engine/core/cvar.h"
#include "engine/core/logging.h"
#include "imgui.h"
#include "imgui_internal.h"

#include "../test_harness.h"

#include <array>
#include <cmath>
#include <cstddef>
#include <cstring>
#include <initializer_list>

namespace {

using engine::editor::accent_colors;
using engine::editor::AccentColors;
using engine::editor::contrast_ratio;
using engine::editor::EditorAccent;
using engine::editor::EditorTheme;
using engine::editor::kEditorAccentCount;
using engine::editor::theme_tokens;
using engine::editor::ThemeColor;
using engine::editor::ThemeTokens;

constexpr std::array<EditorTheme, 2> kThemes = {EditorTheme::Dark,
                                                 EditorTheme::Light};

/// The surfaces text and symbols are drawn on.
std::array<ThemeColor, 5> surfaces(const ThemeTokens &t) noexcept {
  return {t.canvas, t.panel, t.raised, t.control, t.hover};
}

/// The lowest contrast `color` reaches against the theme's surfaces.
float worst_contrast(ThemeColor color, const ThemeTokens &t) noexcept {
  float worst = 21.0F;
  for (const ThemeColor surface : surfaces(t)) {
    const float ratio = contrast_ratio(color, surface);
    worst = (ratio < worst) ? ratio : worst;
  }
  return worst;
}

/// WCAG's definition fixes black on white at 21 and a colour on itself at
/// 1; the luminance is a float power curve, so 1e-3 covers its rounding.
void check_contrast_definition(engine::tests::TestContext &t) noexcept {
  t.check(std::fabs(contrast_ratio(0x000000FFU, 0xFFFFFFFFU) - 21.0F) < 1e-3F,
          "black on white is 21:1");
  t.check(std::fabs(contrast_ratio(0x5B57E8FFU, 0x5B57E8FFU) - 1.0F) < 1e-6F,
          "a colour on itself is 1:1");
  t.check(contrast_ratio(0x17181BFFU, 0xECECEFFFU) ==
              contrast_ratio(0xECECEFFFU, 0x17181BFFU),
          "contrast is symmetric");
  t.check(contrast_ratio(0xFFFFFF00U, 0x000000FFU) ==
              contrast_ratio(0xFFFFFFFFU, 0x000000FFU),
          "alpha is ignored");
}

void check_token_contrast(engine::tests::TestContext &t) noexcept {
  for (const EditorTheme theme : kThemes) {
    const ThemeTokens &k = theme_tokens(theme);
    const char *name = engine::editor::editor_theme_name(theme);
    const std::array<ThemeColor, 9> text = {
        k.text,        k.textSecondary, k.textTertiary, k.successText,
        k.warningText, k.dangerText,    k.axisX,        k.axisY,
        k.axisZ};
    bool textOk = true;
    for (const ThemeColor color : text) {
      textOk = textOk && (worst_contrast(color, k) >= 4.5F);
    }
    t.check(textOk, name);
    const std::array<ThemeColor, 8> graphics = {
        k.icon, k.success, k.warning, k.danger,
        k.folder, k.script, k.prefab, k.audio};
    bool graphicsOk = true;
    for (const ThemeColor color : graphics) {
      graphicsOk = graphicsOk && (worst_contrast(color, k) >= 3.0F);
    }
    t.check(graphicsOk, name);
    t.check(contrast_ratio(k.text, k.textTertiary) > 1.0F,
            "tertiary text differs from text");
  }
  for (std::uint8_t i = 0U; i < kEditorAccentCount; ++i) {
    const auto accent = static_cast<EditorAccent>(i);
    for (const EditorTheme theme : kThemes) {
      const AccentColors a = accent_colors(accent, theme);
      t.check(contrast_ratio(0xFFFFFFFFU, a.base) >= 4.5F,
              engine::editor::editor_accent_name(accent));
      t.check(worst_contrast(a.text, theme_tokens(theme)) >= 4.5F,
              engine::editor::editor_accent_name(accent));
      t.check(contrast_ratio(a.onBase, a.base) >= 4.5F,
              "what is drawn on the accent reads at 4.5:1");
      t.check((a.soft & 0xFFU) < 0xFFU, "the soft accent is translucent");
      t.check((a.soft & 0xFFFFFF00U) == (a.base & 0xFFFFFF00U),
              "the soft accent is the base colour");
    }
  }
}

/// `top` drawn over the opaque `bottom`, as its alpha blends it.
ThemeColor over(ThemeColor top, ThemeColor bottom) noexcept {
  const float alpha = static_cast<float>(top & 0xFFU) / 255.0F;
  ThemeColor out = 0xFFU;
  for (const unsigned shift : {24U, 16U, 8U}) {
    const auto above = static_cast<float>((top >> shift) & 0xFFU);
    const auto below = static_cast<float>((bottom >> shift) & 0xFFU);
    const float mixed = below + ((above - below) * alpha);
    out |= static_cast<ThemeColor>(std::lround(mixed)) << shift;
  }
  return out;
}

/// What is drawn on the Scene view's glass reads over the darkest and the
/// brightest scene there is: the glass lets some of the scene through, so
/// neither is the glass's own colour.
void check_glass_contrast(engine::tests::TestContext &t) noexcept {
  for (const EditorTheme theme : kThemes) {
    const ThemeTokens &k = theme_tokens(theme);
    const char *name = engine::editor::editor_theme_name(theme);
    t.check((k.glass & 0xFFU) < 0xFFU, "the glass is translucent");
    for (const ThemeColor scene : {0x000000FFU, 0xFFFFFFFFU}) {
      const ThemeColor ground = over(k.glass, scene);
      bool textOk = true;
      for (const ThemeColor color : {k.text, k.textSecondary, k.textTertiary}) {
        textOk = textOk && (contrast_ratio(color, ground) >= 4.5F);
      }
      for (std::uint8_t i = 0U; i < kEditorAccentCount; ++i) {
        // A tool that is on: its accent's text on its soft fill.
        const AccentColors a =
            accent_colors(static_cast<EditorAccent>(i), theme);
        textOk =
            textOk && (contrast_ratio(a.text, over(a.soft, ground)) >= 4.5F);
      }
      t.check(textOk, name);
      bool graphicsOk = true;
      for (const ThemeColor color : {k.icon, k.axisX, k.axisY, k.axisZ}) {
        graphicsOk = graphicsOk && (contrast_ratio(color, ground) >= 3.0F);
      }
      t.check(graphicsOk, name);
    }
  }
}

void check_names(engine::tests::TestContext &t) noexcept {
  for (const EditorTheme theme : kThemes) {
    EditorTheme parsed = (theme == EditorTheme::Dark) ? EditorTheme::Light
                                                      : EditorTheme::Dark;
    t.check(engine::editor::parse_editor_theme(
                engine::editor::editor_theme_name(theme), &parsed) &&
                (parsed == theme),
            "a theme name round-trips");
  }
  for (std::uint8_t i = 0U; i < kEditorAccentCount; ++i) {
    const auto accent = static_cast<EditorAccent>(i);
    EditorAccent parsed = static_cast<EditorAccent>((i + 1U) %
                                                    kEditorAccentCount);
    t.check(engine::editor::parse_editor_accent(
                engine::editor::editor_accent_name(accent), &parsed) &&
                (parsed == accent),
            "an accent name round-trips");
  }
  EditorTheme theme = EditorTheme::Dark;
  t.check(engine::editor::parse_editor_theme("LIGHT", &theme) &&
              (theme == EditorTheme::Light),
          "theme names ignore case");
  EditorAccent accent = EditorAccent::Jade;
  t.check(!engine::editor::parse_editor_accent("purple", &accent) &&
              (accent == EditorAccent::Jade),
          "an unknown accent is refused and changes nothing");
  t.check(!engine::editor::parse_editor_accent("", &accent) &&
              (accent == EditorAccent::Jade),
          "an empty accent is refused");
  t.check(!engine::editor::parse_editor_theme(nullptr, &theme) &&
              (theme == EditorTheme::Light),
          "a null theme is refused");
  t.check(!engine::editor::parse_editor_theme("darker", &theme),
          "a theme name must match whole");
}

bool same(const ImVec4 &a, const ImVec4 &b) noexcept {
  return (a.x == b.x) && (a.y == b.y) && (a.z == b.z) && (a.w == b.w);
}

void check_mapping(engine::tests::TestContext &t) noexcept {
  ImGuiStyle style{};
  const ImVec4 sentinel(0.123F, 0.456F, 0.789F, 0.5F);
  for (ImVec4 &color : style.Colors) {
    color = sentinel;
  }
  engine::editor::apply_theme_colors(style, EditorTheme::Light,
                                     EditorAccent::Jade);
  bool everySlot = true;
  for (const ImVec4 &color : style.Colors) {
    everySlot = everySlot && !same(color, sentinel);
  }
  t.check(everySlot, "every ImGui colour slot is painted");
  const ThemeTokens &k = theme_tokens(EditorTheme::Light);
  const AccentColors a = accent_colors(EditorAccent::Jade, EditorTheme::Light);
  using engine::editor::theme_color_vec4;
  t.check(same(style.Colors[ImGuiCol_WindowBg], theme_color_vec4(k.panel)),
          "panels are the panel token");
  t.check(same(style.Colors[ImGuiCol_Text], theme_color_vec4(k.text)),
          "text is the text token");
  t.check(same(style.Colors[ImGuiCol_Header], theme_color_vec4(a.soft)),
          "selection is the soft accent");
  t.check(same(style.Colors[ImGuiCol_SliderGrab], theme_color_vec4(a.base)),
          "slider grabs are the accent");
  t.check(same(style.Colors[ImGuiCol_FrameBg], theme_color_vec4(k.control)),
          "fields are the control token");
}

/// Drives the cvars, the layout file section and the per-frame refresh
/// with a live ImGui context.
void check_preference(engine::tests::TestContext &t) noexcept {
  ImGuiContext *context = ImGui::CreateContext();
  ImGui::GetIO().IniFilename = nullptr;
  t.check(engine::core::initialize_cvars(), "initialize cvars");
  engine::editor::register_editor_theme();
  engine::editor::register_editor_theme();
  t.check(std::strcmp(engine::core::cvar_get_string("editor.theme", ""),
                      "dark") == 0,
          "the theme defaults to dark");
  t.check(std::strcmp(engine::core::cvar_get_string("editor.accent", ""),
                      "iris") == 0,
          "the accent defaults to iris");

  engine::editor::paint_editor_theme();
  const ImVec4 darkPanel =
      engine::editor::theme_color_vec4(theme_tokens(EditorTheme::Dark).panel);
  t.check(same(ImGui::GetStyle().Colors[ImGuiCol_WindowBg], darkPanel),
          "the first paint uses the default theme");
  t.check(!engine::editor::refresh_editor_theme(),
          "an unchanged choice does not repaint");

  t.check(engine::core::cvar_set_string("editor.theme", "light") &&
              engine::core::cvar_set_string("editor.accent", "ember"),
          "choose light and ember");
  GImGui->SettingsDirtyTimer = 0.0F;
  t.check(engine::editor::refresh_editor_theme(),
          "a changed choice repaints");
  t.check(GImGui->SettingsDirtyTimer > 0.0F,
          "a repaint marks the layout file to be saved");
  const ThemeTokens &light = theme_tokens(EditorTheme::Light);
  t.check(same(ImGui::GetStyle().Colors[ImGuiCol_WindowBg],
               engine::editor::theme_color_vec4(light.panel)) &&
              (engine::editor::current_editor_theme() == EditorTheme::Light) &&
              (engine::editor::current_editor_accent() == EditorAccent::Ember),
          "the style is the light theme with the ember accent");
  t.check(same(engine::editor::theme_tone_color(
                   engine::editor::ThemeTone::Danger),
               engine::editor::theme_color_vec4(light.dangerText)),
          "status tones follow the painted theme");
  t.check(!engine::editor::refresh_editor_theme(), "and repaints only once");

  t.check(engine::core::cvar_set_string("editor.theme", "purple"),
          "type an unknown theme");
  t.check(!engine::editor::refresh_editor_theme() &&
              (engine::editor::current_editor_theme() == EditorTheme::Light),
          "an unknown theme keeps the painted one");

  // The layout file keeps the last good choice, never the unknown name.
  std::size_t size = 0U;
  const char *saved = ImGui::SaveIniSettingsToMemory(&size);
  t.check((saved != nullptr) &&
              (std::strstr(saved, "[EngineAppearance][Editor]\n"
                                  "Theme=light\nAccent=ember\n") != nullptr),
          "the layout file stores the theme and accent");
  char copy[4096] = {};
  const bool fits = size < sizeof(copy);
  t.check(fits, "the saved layout fits the test buffer");
  if (fits) {
    std::memcpy(copy, saved, size);
  }
  t.check(engine::core::cvar_set_string("editor.theme", "dark") &&
              engine::core::cvar_set_string("editor.accent", "iris"),
          "reset the choice");
  ImGui::LoadIniSettingsFromMemory(copy, size);
  t.check((std::strcmp(engine::core::cvar_get_string("editor.theme", ""),
                       "light") == 0) &&
              (std::strcmp(engine::core::cvar_get_string("editor.accent", ""),
                           "ember") == 0),
          "loading the layout file restores the choice");

  const char malformed[] = "[EngineAppearance][Editor]\n"
                           "Theme=sepia\nAccent=mauve\n\n";
  ImGui::LoadIniSettingsFromMemory(malformed, sizeof(malformed) - 1U);
  t.check((std::strcmp(engine::core::cvar_get_string("editor.theme", ""),
                       "light") == 0) &&
              (std::strcmp(engine::core::cvar_get_string("editor.accent", ""),
                           "ember") == 0),
          "unknown stored names are ignored");

  engine::core::shutdown_cvars();
  ImGui::DestroyContext(context);
}

} // namespace

int main() {
  engine::tests::TestContext t;
  static_cast<void>(engine::core::initialize_logging());
  check_contrast_definition(t);
  check_token_contrast(t);
  check_glass_contrast(t);
  check_names(t);
  check_mapping(t);
  check_preference(t);
  engine::core::shutdown_logging();
  return t.finish("editor_theme");
}
