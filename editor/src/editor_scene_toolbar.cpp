// Implements the Scene view's tool strip (editor_scene_toolbar.h). Every
// control acts on the same session state and actions as its shortcut, so
// the strip, the keys and the menus never disagree.

#include "editor_scene_toolbar.h"

#include "editor_facet_controls.h"
#include "editor_panels_diagnostics.h"
#include "editor_session.h"
#include "editor_shortcuts.h"
#include "editor_theme.h"


#include "engine/core/cvar.h"
#include "engine/editor/editor_camera.h"
#include "imgui.h"
#include "imgui_internal.h"

#include "ImGuizmo.h"

namespace engine::editor {

namespace {

/// One transform tool button: on while it is the current tool.
void tool_button(const char *id, Symbol symbol, ImGuizmo::OPERATION op,
                 const char *purpose, EditorAction action) noexcept {
  char tooltip[96] = {};
  SymbolButton button{};
  button.id = id;
  button.symbol = symbol;
  button.on = editor_session().gizmoOp == op;
  button.tooltip = action_tooltip(tooltip, sizeof(tooltip), purpose, action);
  if (symbol_button(button)) {
    editor_session().gizmoOp = op;
  }
}

/// Move, Rotate and Scale, then the handles' axes. Scale always works on
/// the entity's own axes (ImGuizmo forces it: a scale along a world axis
/// would shear a rotated entity), so the toggle shows Local while Scale is
/// active and says why.
void draw_transform_tools() noexcept {
  tool_button("##tool_move", Symbol::Move, ImGuizmo::TRANSLATE, "Move",
              EditorAction::GizmoTranslate);
  ImGui::SameLine();
  tool_button("##tool_rotate", Symbol::Rotate, ImGuizmo::ROTATE, "Rotate",
              EditorAction::GizmoRotate);
  ImGui::SameLine();
  tool_button("##tool_scale", Symbol::Scale, ImGuizmo::SCALE, "Scale",
              EditorAction::GizmoScale);
  ImGui::SameLine();
  const bool scaling = editor_session().gizmoOp == ImGuizmo::SCALE;
  const bool worldAxes = editor_session().gizmoWorldSpace && !scaling;
  char tooltip[128] = {};
  SymbolButton axes{};
  axes.id = "##tool_space";
  axes.symbol = worldAxes ? Symbol::World : Symbol::Local;
  axes.tooltip = action_tooltip(
      tooltip, sizeof(tooltip),
      scaling ? "Scale always uses the entity's own axes; this switches "
                "move and rotate"
              : (worldAxes ? "Handles on the world's axes"
                           : "Handles on the entity's own axes"),
      EditorAction::GizmoSpace);
  if (symbol_button(axes)) {
    static_cast<void>(run_editor_action(EditorAction::GizmoSpace));
  }
}

/// A symbol toggle over `value`, marking the layout dirty when `saved`
/// says the toggle is a stored preference.
void view_toggle(const char *id, Symbol symbol, bool *value,
                 const char *tooltip, bool saved) noexcept {
  SymbolButton button{};
  button.id = id;
  button.symbol = symbol;
  button.on = *value;
  button.tooltip = tooltip;
  if (symbol_button(button)) {
    *value = !*value;
    if (saved) {
      ImGui::MarkIniSettingsDirty();
    }
  }
}

/// The grid and snap toggles and the snap step, whose field holds its
/// widest value at every UI scale.
void draw_grid_and_snap() noexcept {
  view_toggle("##view_grid", Symbol::Grid, &editor_session().showGrid,
              "The Scene view's ground grid; its spacing follows the zoom",
              true);
  ImGui::SameLine();
  view_toggle("##view_snap", Symbol::Snap, &editor_session().snapEnabled,
              "Snap moves, rotations and scales to the step beside it",
              false);
  ImGui::SameLine();
  const float framePadding = ImGui::GetStyle().FramePadding.x * 2.0F;
  ImGui::SetNextItemWidth(ImGui::CalcTextSize("90 deg").x + framePadding);
  if (editor_session().gizmoOp == ImGuizmo::ROTATE) {
    ImGui::DragFloat("##SnapStep", &editor_session().snapAngleDegrees, 1.0F,
                     1.0F, 90.0F, "%.0f deg");
  } else {
    ImGui::DragFloat("##SnapStep", &editor_session().snapStep, 0.05F, 0.05F,
                     10.0F, "%.2f");
  }
  ImGui::SetItemTooltip("Snap step");
}

/// The stats overlay toggle, a cvar and a saved preference.
void draw_stats_toggle() noexcept {
  bool showStats = core::cvar_get_bool(kShowStatsCvar, false);
  const bool before = showStats;
  view_toggle("##view_stats", Symbol::Stats, &showStats,
              "Frame rate, draw calls and memory over the Game view; "
              "Window > Profiler has the detail",
              true);
  if (showStats != before) {
    static_cast<void>(core::cvar_set_bool(kShowStatsCvar, showStats));
  }
}

/// The camera's fly speed, against the strip's right edge at `right`.
void draw_fly_speed(float right) noexcept {
  const ImGuiStyle &style = ImGui::GetStyle();
  const float speedWidth =
      ImGui::CalcTextSize("100.00 m/s").x + (style.FramePadding.x * 2.0F);
  const float glyph = editor_px(16.0F);
  const float speedX = right - speedWidth - glyph - style.ItemInnerSpacing.x;
  if (speedX > ImGui::GetCursorScreenPos().x) {
    ImGui::SetCursorScreenPos(ImVec2(speedX, ImGui::GetCursorScreenPos().y));
  }
  const ImVec2 glyphAt = ImGui::GetCursorScreenPos();
  ImGui::Dummy(ImVec2(glyph, ImGui::GetFrameHeight()));
  draw_symbol(ImGui::GetWindowDrawList(), Symbol::Camera,
              ImVec2(glyphAt.x,
                     glyphAt.y + ((ImGui::GetFrameHeight() - glyph) * 0.5F)),
              glyph, theme_color_u32(current_theme_tokens().icon));
  ImGui::SameLine(0.0F, style.ItemInnerSpacing.x);
  ImGui::SetNextItemWidth(speedWidth);
  float &flySpeed = editor_session().editorCamera.flySpeed;
  if (ImGui::DragFloat(
          "##FlySpeed", &flySpeed, 0.05F, EditorCamera::kMinFlySpeed,
          EditorCamera::kMaxFlySpeed, "%.2f m/s",
          ImGuiSliderFlags_AlwaysClamp | ImGuiSliderFlags_Logarithmic)) {
    ImGui::MarkIniSettingsDirty();
  }
  ImGui::SetItemTooltip("Fly speed: hold the right mouse button in the "
                        "Scene view and use WASD, Q/E; Shift is four times "
                        "as fast, the wheel changes the speed");
}

} // namespace

void draw_scene_tool_strip() noexcept {
  const ImGuiStyle &style = ImGui::GetStyle();
  const float pad = editor_px(6.0F);
  const float stripHeight = ImGui::GetFrameHeight() + (pad * 2.0F);
  const ImVec2 origin = ImGui::GetCursorScreenPos();
  const float width = ImGui::GetContentRegionAvail().x;
  ImGui::SetCursorScreenPos(ImVec2(origin.x + pad, origin.y + pad));
  ImGui::PushStyleVar(ImGuiStyleVar_ItemSpacing,
                      ImVec2(editor_px(2.0F), style.ItemSpacing.y));
  draw_transform_tools();
  ImGui::SameLine();
  toolbar_rule();
  ImGui::SameLine();
  draw_grid_and_snap();
  ImGui::SameLine();
  toolbar_rule();
  ImGui::SameLine();
  draw_stats_toggle();
  ImGui::SameLine();
  draw_fly_speed(origin.x + width - pad);
  ImGui::PopStyleVar();

  // A hairline under the strip, then the cursor at the view's top.
  const float bottom = origin.y + stripHeight;
  ImGui::GetWindowDrawList()->AddLine(
      ImVec2(origin.x, bottom - 0.5F), ImVec2(origin.x + width, bottom - 0.5F),
      theme_color_u32(current_theme_tokens().hairline));
  ImGui::SetCursorScreenPos(ImVec2(origin.x, bottom));
}

} // namespace engine::editor
