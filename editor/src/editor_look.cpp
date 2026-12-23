// Implements the editor's look at a UI scale (editor_look.h).

#include "editor_look.h"

#include "editor_fonts.h"
#include "editor_session.h"
#include "editor_theme.h"
#include "editor_transform_gizmo.h"

#include "engine/core/cvar.h"
#include "engine/core/platform.h"

#include "imgui.h"
#include "imgui_internal.h"

#include <algorithm>
#include <cmath>
#include <cstdio>

namespace engine::editor {

namespace {

constexpr const char *kInterfaceScaleCvar = "editor.ui_scale";
constexpr const char *kCjkFontCvar = "editor.cjk_font";

/// The body text's height at a UI scale of 1.
constexpr float kBodyFontPixels = 15.0F;

char g_loadedCjkFont[512] = {};

/// The sizes of a style that are how thick a line is.
constexpr float ImGuiStyle::*kLineSizes[] = {
    &ImGuiStyle::WindowBorderSize,        &ImGuiStyle::ChildBorderSize,
    &ImGuiStyle::PopupBorderSize,         &ImGuiStyle::FrameBorderSize,
    &ImGuiStyle::TabBorderSize,           &ImGuiStyle::TabBarBorderSize,
    &ImGuiStyle::TabBarOverlineSize,      &ImGuiStyle::TreeLinesSize,
    &ImGuiStyle::ImageBorderSize,         &ImGuiStyle::SeparatorSize,
    &ImGuiStyle::SeparatorTextBorderSize, &ImGuiStyle::DragDropTargetBorderSize,
};

/// Scales `style`, unscaled so far. ImGui rounds every size down, which at a
/// scale under 1 would leave a line of one pixel none, and the pointer it
/// draws itself no size: neither becomes less than 1.
void scale_style(ImGuiStyle &style, float scale) noexcept {
  const ImGuiStyle unscaled = style;
  style.ScaleAllSizes(scale);
  for (float ImGuiStyle::*const line : kLineSizes) {
    if (unscaled.*line > 0.0F) {
      style.*line = std::max(style.*line, 1.0F);
    }
  }
  style.MouseCursorScale = std::max(style.MouseCursorScale, 1.0F);
}

/// What every size is multiplied by. The display's part is its content
/// scale: the ImGui SDL3 backend already draws at the window's pixel
/// density, so a Retina display's 2 would size the interface twice.
float wanted_scale() noexcept {
  return core::platform_content_scale() * interface_scale();
}

/// Sets every size at `scale`. Scaling a style rounds its sizes, so each
/// scale starts from the unscaled metrics rather than from the last one's.
void apply_sizes(float scale) noexcept {
  editor_session().uiScale = scale;
  ImGuiStyle &style = ImGui::GetStyle();
  style = ImGuiStyle{};
  apply_theme_metrics(style);
  paint_editor_theme();
  scale_style(style, scale);
  style.FontSizeBase = kBodyFontPixels * scale;
  configure_transform_gizmo(scale);
}

} // namespace

void register_look_cvars() noexcept {
  static_cast<void>(core::cvar_register_float(
      kInterfaceScaleCvar, 1.0F,
      "Interface scale of the editor, over the display's own (0.5 to 3). "
      "Applies on the next frame; Edit > Preferences sets it"));
  static_cast<void>(core::cvar_register_string(
      kCjkFontCvar, "",
      "Font file for Chinese and Japanese text in the editor; empty uses the "
      "bundled Noto Sans SC. Set from Edit > Preferences"));
}

float interface_scale() noexcept {
  const float chosen = core::cvar_get_float(kInterfaceScaleCvar, 1.0F);
  return std::isfinite(chosen)
             ? std::clamp(chosen, kMinInterfaceScale, kMaxInterfaceScale)
             : 1.0F;
}

void set_interface_scale(float scale) noexcept {
  static_cast<void>(core::cvar_set_float(kInterfaceScaleCvar, scale));
}

const char *chosen_cjk_font() noexcept {
  return core::cvar_get_string(kCjkFontCvar, "");
}

void choose_cjk_font(const char *path) noexcept {
  static_cast<void>(core::cvar_set_string(kCjkFontCvar, path));
}

void build_editor_look() noexcept {
  const float scale = wanted_scale();
  // The bitmap default reads as a debug tool's; see editor_fonts.h. The
  // preference that names the CJK face was read with the layout.
  const EditorFontResult fonts = load_editor_fonts(
      ImGui::GetIO().Fonts, kBodyFontPixels * scale, chosen_cjk_font());
  std::snprintf(g_loadedCjkFont, sizeof(g_loadedCjkFont), "%s", fonts.cjkPath);
  apply_sizes(scale);
}

const char *loaded_cjk_font() noexcept { return g_loadedCjkFont; }

void refresh_editor_scale() noexcept {
  const float scale = wanted_scale();
  if (scale == editor_session().uiScale) {
    return;
  }
  apply_sizes(scale);
  // A change from the console or an agent is kept like one made in
  // Preferences.
  ImGui::MarkIniSettingsDirty();
}

} // namespace engine::editor
