// Applies the Scene view gizmo's look and axis behaviour declared in
// editor_transform_gizmo.h to ImGuizmo's global style and context.

#include "editor_transform_gizmo.h"

#include "imgui.h"

#include "ImGuizmo.h"

#include "editor_theme.h"

namespace engine::editor {

namespace {

/// The handle under the mouse or being dragged: a yellow none of the three
/// axes' colours can be taken for.
constexpr ThemeColor kHeldHandle = 0xFFDC40E6U;

/// Colours the handles by axis as the rest of the editor does. The dark
/// theme's bright tones serve both themes: what lies under the gizmo is the
/// scene, not a panel.
void colour_handles(ImGuizmo::Style &style) noexcept {
  const ThemeTokens &tokens = theme_tokens(EditorTheme::Dark);
  const ThemeColor axes[3] = {tokens.axisX, tokens.axisY, tokens.axisZ};
  // A plane's square is seen through, so it does not hide what it moves.
  constexpr float kPlaneAlpha = 0.4F;
  for (int axis = 0; axis < 3; ++axis) {
    const ImVec4 colour = theme_color_vec4(axes[axis]);
    style.Colors[ImGuizmo::DIRECTION_X + axis] = colour;
    style.Colors[ImGuizmo::PLANE_X + axis] =
        ImVec4(colour.x, colour.y, colour.z, kPlaneAlpha);
  }
  const ImVec4 held = theme_color_vec4(kHeldHandle);
  style.Colors[ImGuizmo::SELECTION] = held;
  style.Colors[ImGuizmo::ROTATION_USING_BORDER] = held;
  style.Colors[ImGuizmo::ROTATION_USING_FILL] =
      ImVec4(held.x, held.y, held.z, kPlaneAlpha);
}

} // namespace

void configure_transform_gizmo(float uiScale) noexcept {
  const ImGuizmo::Style defaults{};
  ImGuizmo::Style &style = ImGuizmo::GetStyle();
  style.TranslationLineThickness = defaults.TranslationLineThickness * uiScale;
  style.TranslationLineArrowSize = defaults.TranslationLineArrowSize * uiScale;
  style.RotationLineThickness = defaults.RotationLineThickness * uiScale;
  style.RotationOuterLineThickness =
      defaults.RotationOuterLineThickness * uiScale;
  style.ScaleLineThickness = defaults.ScaleLineThickness * uiScale;
  style.ScaleLineCircleSize = defaults.ScaleLineCircleSize * uiScale;
  style.HatchedAxisLineThickness = defaults.HatchedAxisLineThickness * uiScale;
  style.CenterCircleSize = defaults.CenterCircleSize * uiScale;
  colour_handles(style);
  ImGuizmo::AllowAxisFlip(false);
}

} // namespace engine::editor
