// Applies the Scene view gizmo's look and axis behaviour declared in
// editor_transform_gizmo.h to ImGuizmo's global style and context.

#include "editor_transform_gizmo.h"

#include "imgui.h"

#include "ImGuizmo.h"

namespace engine::editor {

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
  ImGuizmo::AllowAxisFlip(false);
}

} // namespace engine::editor
