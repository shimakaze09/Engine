// Implements the Scene view's overlays (editor_scene_overlays.h): each a
// glass panel holding Facet symbol buttons, placed against a corner of the
// view's image, its rectangle kept so a press on it never reaches the view.

#include "editor_scene_overlays.h"

#include "editor_facet_controls.h"
#include "editor_orientation_gizmo.h"
#include "editor_panels_diagnostics.h"
#include "editor_session.h"
#include "editor_shortcuts.h"
#include "editor_theme.h"

#include <cstdio>

#include "engine/core/cvar.h"
#include "engine/editor/editor_camera.h"
#include "imgui.h"
#include "imgui_internal.h"

#include "ImGuizmo.h"

namespace engine::editor {

namespace {

/// A hairline across the tool rail between groups of tools.
void horizontal_rule() noexcept {
  const ImVec2 at = ImGui::GetCursorScreenPos();
  const float width = ImGui::GetFrameHeight();
  const float y = at.y + editor_px(3.0F);
  ImGui::GetWindowDrawList()->AddLine(
      ImVec2(at.x + editor_px(4.0F), y), ImVec2(at.x + width - editor_px(4.0F), y),
      theme_color_u32(current_theme_tokens().hairlineStrong), editor_px(1.0F));
  ImGui::Dummy(ImVec2(width, editor_px(6.0F)));
}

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

/// Move, Rotate and Scale, then the handles' axes, one under another.
/// Scale always works on the entity's own axes (ImGuizmo forces it: a
/// scale along a world axis would shear a rotated entity), so the toggle
/// shows Local while Scale is active and says why.
void draw_transform_tools() noexcept {
  tool_button("##tool_move", Symbol::Move, ImGuizmo::TRANSLATE, "Move",
              EditorAction::GizmoTranslate);
  tool_button("##tool_rotate", Symbol::Rotate, ImGuizmo::ROTATE, "Rotate",
              EditorAction::GizmoRotate);
  tool_button("##tool_scale", Symbol::Scale, ImGuizmo::SCALE, "Scale",
              EditorAction::GizmoScale);
  horizontal_rule();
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

/// The 2D view toggle, on while the view is 2D.
void draw_2d_toggle() noexcept {
  bool view2D = editor_session().editorCamera.view2D;
  if (segment_toggle("2D##view_2d", &view2D)) {
    static_cast<void>(run_editor_action(EditorAction::Toggle2D));
  }
  char tooltip[128] = {};
  ImGui::SetItemTooltip(
      "%s", action_tooltip(tooltip, sizeof(tooltip),
                           "2D view: looks at the XY plane, orthographic, "
                           "with the orbit locked",
                           EditorAction::Toggle2D));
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
  ImGui::SetNextItemWidth(ImGui::CalcTextSize("10.00").x + framePadding);
  if (editor_session().gizmoOp == ImGuizmo::ROTATE) {
    ImGui::DragFloat("##SnapStep", &editor_session().snapAngleDegrees, 1.0F,
                     1.0F, 90.0F, "%.0f");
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

/// The camera's fly speed: the camera's symbol and its field.
void draw_fly_speed() noexcept {
  const ImGuiStyle &style = ImGui::GetStyle();
  const float speedWidth =
      ImGui::CalcTextSize("100.00").x + (style.FramePadding.x * 2.0F);
  const float glyph = editor_px(16.0F);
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
          EditorCamera::kMaxFlySpeed, "%.2f",
          ImGuiSliderFlags_AlwaysClamp | ImGuiSliderFlags_Logarithmic)) {
    ImGui::MarkIniSettingsDirty();
  }
  ImGui::SetItemTooltip("Fly speed: hold the right mouse button in the "
                        "Scene view and use WASD, Q/E; Shift is four times "
                        "as fast, the wheel changes the speed");
}

/// The overlays drawn this frame; a press inside one is the overlay's.
struct OverlayRects final {
  static constexpr int kCapacity = 6;
  ImRect rects[kCapacity];
  int count = 0;
};
OverlayRects g_overlays{};

void remember_overlay(ImVec2 min, ImVec2 max) noexcept {
  if (g_overlays.count < OverlayRects::kCapacity) {
    g_overlays.rects[g_overlays.count++] = ImRect(min, max);
  }
}

/// The room between an overlay's edge and the image's, and inside it.
float overlay_margin() noexcept { return editor_px(10.0F); }
float overlay_padding() noexcept { return editor_px(4.0F); }

/// A glass panel behind `draw`'s controls, from `origin` (or, with
/// `fromBottom`, ending at it), drawn behind them through its own
/// splitter; the panel's rectangle is remembered.
template <typename DrawFn>
void glass_panel(ImVec2 origin, bool fromBottom, DrawFn draw) noexcept {
  static ImDrawListSplitter splitter{};
  ImDrawList *list = ImGui::GetWindowDrawList();
  const float pad = overlay_padding();
  // A bottom panel is placed from last frame's height, kept per origin.
  ImGuiStorage *storage = ImGui::GetStateStorage();
  const ImGuiID key = ImGui::GetID(fromBottom ? "##glass_bottom" : "##glass");
  const float height = storage->GetFloat(key, ImGui::GetFrameHeight() + pad * 2.0F);
  const ImVec2 min(origin.x, fromBottom ? origin.y - height : origin.y);
  splitter.Split(list, 2);
  splitter.SetCurrentChannel(list, 1);
  ImGui::SetCursorScreenPos(ImVec2(min.x + pad, min.y + pad));
  ImGui::BeginGroup();
  draw();
  ImGui::EndGroup();
  const ImVec2 max(ImGui::GetItemRectMax().x + pad,
                   ImGui::GetItemRectMax().y + pad);
  storage->SetFloat(key, max.y - min.y);
  splitter.SetCurrentChannel(list, 0);
  const ThemeTokens &tokens = current_theme_tokens();
  const float rounding = editor_px(10.0F);
  list->AddRectFilled(min, max, theme_color_u32(tokens.glass), rounding);
  list->AddRect(min, max, theme_color_u32(tokens.glassBorder), rounding);
  splitter.Merge(list);
  remember_overlay(min, max);
}

/// The selected entity's name and position, against the image's bottom
/// right, read only.
void draw_selection_chip(ImVec2 imageMax) noexcept {
  const runtime::Entity entity = selected_entity();
  runtime::World *world = editor_session().world;
  runtime::Transform transform{};
  if ((world == nullptr) || (entity == runtime::kInvalidEntity) ||
      !world->get_transform(entity, &transform)) {
    return;
  }
  runtime::NameComponent name{};
  char title[sizeof(runtime::NameComponent::name) + 16U] = {};
  if (world->get_name_component(entity, &name) && (name.name[0] != '\0')) {
    std::snprintf(title, sizeof(title), "%s", name.name);
  } else {
    std::snprintf(title, sizeof(title), "Entity [%u]", entity.index);
  }
  char position[64] = {};
  std::snprintf(position, sizeof(position), "%.2f, %.2f, %.2f",
                static_cast<double>(transform.position.x),
                static_cast<double>(transform.position.y),
                static_cast<double>(transform.position.z));
  push_title_font();
  const float titleWidth = ImGui::CalcTextSize(title).x;
  pop_title_font();
  const float gap = editor_px(8.0F);
  const float width = titleWidth + gap + ImGui::CalcTextSize(position).x +
                      (overlay_padding() * 2.0F) + editor_px(8.0F);
  const ImVec2 origin(imageMax.x - overlay_margin() - width,
                      imageMax.y - overlay_margin());
  glass_panel(origin, true, [&]() noexcept {
    ImGui::Dummy(ImVec2(editor_px(2.0F), ImGui::GetFrameHeight()));
    ImGui::SameLine(0.0F, editor_px(2.0F));
    const float textY = ImGui::GetCursorPosY() + ImGui::GetStyle().FramePadding.y;
    ImGui::SetCursorPosY(textY);
    push_title_font();
    ImGui::TextUnformatted(title);
    pop_title_font();
    ImGui::SameLine(0.0F, gap);
    ImGui::SetCursorPosY(textY);
    ImGui::TextDisabled("%s", position);
  });
}

/// The projection under the orientation gizmo, centred on `centreX` from
/// `top`: Persp or Ortho, switching on a click.
void draw_projection_chip(float centreX, float top) noexcept {
  const char *label = editor_session().editorCamera.orthographic
                          ? "Ortho###view_projection"
                          : "Persp###view_projection";
  const float width = segment_width(label) + (overlay_padding() * 2.0F);
  glass_panel(ImVec2(centreX - (width * 0.5F), top), false, [&]() noexcept {
    bool on = false;
    if (segment_toggle(label, &on)) {
      static_cast<void>(run_editor_action(EditorAction::ToggleProjection));
    }
    char tooltip[96] = {};
    ImGui::SetItemTooltip("%s", action_tooltip(tooltip, sizeof(tooltip),
                                               "Perspective or orthographic",
                                               EditorAction::ToggleProjection));
  });
}

/// The orientation gizmo against the image's top right, with the
/// projection under it; neither shows in a 2D view, whose direction and
/// projection are fixed.
void draw_view_orientation(ImVec2 imageMin, ImVec2 imageMax) noexcept {
  EditorCamera &camera = editor_session().editorCamera;
  if (camera.view2D) {
    return;
  }
  const float margin = overlay_margin();
  const float radius = editor_px(36.0F);
  const ImVec2 centre(imageMax.x - margin - radius,
                      imageMin.y + margin + radius);
  static_cast<void>(draw_orientation_gizmo(camera, centre, radius));
  remember_overlay(ImVec2(centre.x - radius, centre.y - radius),
                   ImVec2(centre.x + radius, centre.y + radius));
  draw_projection_chip(centre.x, centre.y + radius + editor_px(6.0F));
}

} // namespace

void draw_scene_overlays(ImVec2 imageMin, ImVec2 imageSize) noexcept {
  g_overlays.count = 0;
  if ((imageSize.x <= 0.0F) || (imageSize.y <= 0.0F)) {
    return;
  }
  const float margin = overlay_margin();
  const ImVec2 imageMax(imageMin.x + imageSize.x, imageMin.y + imageSize.y);
  ImGui::PushID("##scene_overlays");
  ImGui::PushStyleVar(ImGuiStyleVar_ItemSpacing,
                      ImVec2(editor_px(2.0F), editor_px(2.0F)));
  glass_panel(ImVec2(imageMin.x + margin, imageMin.y + margin), false,
              []() noexcept { draw_transform_tools(); });
  glass_panel(ImVec2(imageMin.x + margin, imageMax.y - margin), true,
              []() noexcept {
                draw_2d_toggle();
                ImGui::SameLine();
                toolbar_rule();
                ImGui::SameLine();
                draw_grid_and_snap();
                ImGui::SameLine();
                toolbar_rule();
                ImGui::SameLine();
                draw_fly_speed();
                ImGui::SameLine();
                toolbar_rule();
                ImGui::SameLine();
                draw_stats_toggle();
              });
  ImGui::PopStyleVar();
  draw_selection_chip(imageMax);
  draw_view_orientation(imageMin, imageMax);
  ImGui::PopID();
}

bool scene_overlay_contains(ImVec2 point) noexcept {
  for (int i = 0; i < g_overlays.count; ++i) {
    if (g_overlays.rects[i].Contains(point)) {
      return true;
    }
  }
  return false;
}

} // namespace engine::editor
