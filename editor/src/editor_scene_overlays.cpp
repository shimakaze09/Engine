// Implements the Scene view's overlays (editor_scene_overlays.h): each a
// glass panel holding Facet symbol buttons, placed against a corner of the
// view's image where it is clear of the ones before it, its rectangle kept
// so a press on it never reaches the view.

#include "editor_scene_overlays.h"

#include "editor_entity_symbol.h"
#include "editor_facet_controls.h"
#include "editor_facet_tooltip.h"
#include "editor_number_field.h"
#include "editor_orientation_gizmo.h"
#include "editor_panels_diagnostics.h"
#include "editor_session.h"
#include "editor_shortcuts.h"
#include "editor_theme.h"

#include <algorithm>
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
  show_item_tooltip(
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
  const bool turns = editor_session().gizmoOp == ImGuizmo::ROTATE;
  const float least = turns ? 1.0F : 0.05F;
  const float most = turns ? 90.0F : 10.0F;
  static_cast<void>(number_field(
      "##SnapStep", ImGuiDataType_Float,
      turns ? &editor_session().snapAngleDegrees : &editor_session().snapStep,
      NumberDrag{least, &least, &most, turns ? "%.0f" : "%.2f"}));
  show_item_tooltip("Snap step");
}

/// The stats overlay toggle, a cvar and a saved preference.
void draw_stats_toggle() noexcept {
  bool showStats = core::cvar_get_bool(kShowStatsCvar, false);
  const bool before = showStats;
  view_toggle("##view_stats", Symbol::Stats, &showStats,
              "Frame rate, draw calls and memory over the view; "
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
  const NumberDrag drag{
      0.05F, &EditorCamera::kMinFlySpeed, &EditorCamera::kMaxFlySpeed, "%.2f",
      ImGuiSliderFlags_AlwaysClamp | ImGuiSliderFlags_Logarithmic};
  if (number_field("##FlySpeed", ImGuiDataType_Float, &flySpeed, drag)) {
    ImGui::MarkIniSettingsDirty();
  }
  show_item_tooltip("Fly speed: hold the right mouse button in the "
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

void remember_overlay(const ImRect &rect) noexcept {
  if (g_overlays.count < OverlayRects::kCapacity) {
    g_overlays.rects[g_overlays.count++] = rect;
  }
}

/// The room between an overlay's edge and the image's, and inside it.
float overlay_margin() noexcept { return editor_px(10.0F); }
float overlay_padding() noexcept { return editor_px(4.0F); }

/// Whether an overlay at `rect` keeps its margin inside `image` and lies
/// clear of those already drawn this frame.
bool has_room(const ImRect &rect, const ImRect &image) noexcept {
  ImRect inside = image;
  // Half a pixel to spare, so that rounding never hides one that just fits.
  inside.Expand(0.5F - overlay_margin());
  if (!inside.Contains(rect)) {
    return false;
  }
  for (int i = 0; i < g_overlays.count; ++i) {
    if (g_overlays.rects[i].Overlaps(rect)) {
      return false;
    }
  }
  return true;
}

/// The height of a glass panel that holds one row of controls.
float glass_row_height() noexcept {
  return ImGui::GetFrameHeight() + (overlay_padding() * 2.0F);
}

/// A glass panel behind `draw`'s controls with its corner at `min`, drawn
/// behind them through its own splitter. Returns the panel's rectangle,
/// which is remembered.
template <typename DrawFn>
ImRect glass_panel(ImVec2 min, DrawFn draw) noexcept {
  static ImDrawListSplitter splitter{};
  ImDrawList *list = ImGui::GetWindowDrawList();
  const float pad = overlay_padding();
  splitter.Split(list, 2);
  splitter.SetCurrentChannel(list, 1);
  ImGui::SetCursorScreenPos(ImVec2(min.x + pad, min.y + pad));
  ImGui::BeginGroup();
  draw();
  ImGui::EndGroup();
  const ImRect panel(min, ImVec2(ImGui::GetItemRectMax().x + pad,
                                 ImGui::GetItemRectMax().y + pad));
  splitter.SetCurrentChannel(list, 0);
  const ThemeTokens &tokens = current_theme_tokens();
  const float rounding = editor_px(10.0F);
  list->AddRectFilled(panel.Min, panel.Max, theme_color_u32(tokens.glass),
                      rounding);
  list->AddRect(panel.Min, panel.Max, theme_color_u32(tokens.glassBorder),
                rounding);
  splitter.Merge(list);
  remember_overlay(panel);
  return panel;
}

/// The view's own settings at the image's bottom left: the 2D view, the
/// grid and snapping, then the camera's speed and the stats overlay, on a
/// second row where the image is too narrow for one. Returns the panel's
/// rectangle.
ImRect draw_view_settings(const ImRect &image) noexcept {
  const float margin = overlay_margin();
  const ImVec2 spacing = ImGui::GetStyle().ItemSpacing;
  // The width of one row, measured from its halves whichever way they
  // were laid out, so the choice never swings between two frames.
  ImGuiStorage *storage = ImGui::GetStateStorage();
  const ImGuiID key = ImGui::GetID("##settings_width");
  const bool oneRow = storage->GetFloat(key, 0.0F) <=
                      image.GetWidth() - ((margin + overlay_padding()) * 2.0F);
  const float height = glass_row_height() +
                       (oneRow ? 0.0F : (ImGui::GetFrameHeight() + spacing.y));
  const ImVec2 min(image.Min.x + margin, image.Max.y - margin - height);
  return glass_panel(min, [&]() noexcept {
    ImGui::BeginGroup();
    draw_2d_toggle();
    ImGui::SameLine();
    toolbar_rule();
    ImGui::SameLine();
    draw_grid_and_snap();
    ImGui::EndGroup();
    float width = ImGui::GetItemRectSize().x;
    if (oneRow) {
      ImGui::SameLine();
      toolbar_rule();
      ImGui::SameLine();
    }
    ImGui::BeginGroup();
    draw_fly_speed();
    ImGui::SameLine();
    toolbar_rule();
    ImGui::SameLine();
    draw_stats_toggle();
    ImGui::EndGroup();
    width +=
        ImGui::GetItemRectSize().x + toolbar_rule_width() + (spacing.x * 2.0F);
    storage->SetFloat(key, width);
  });
}

/// The transform tools at the image's top left, where they stand clear of
/// the view's settings. Returns the panel's rectangle, empty when it is
/// not drawn.
ImRect draw_tool_rail(const ImRect &image) noexcept {
  const float margin = overlay_margin();
  const ImVec2 min(image.Min.x + margin, image.Min.y + margin);
  // Four buttons and the rule between them.
  const float side = ImGui::GetFrameHeight();
  const float spacing = ImGui::GetStyle().ItemSpacing.y;
  const float pad = overlay_padding() * 2.0F;
  const ImVec2 max(min.x + side + pad, min.y + (side * 4.0F) + editor_px(6.0F) +
                                           (spacing * 4.0F) + pad);
  if (!has_room(ImRect(min, max), image)) {
    return ImRect(image.Min, image.Min);
  }
  return glass_panel(min, []() noexcept { draw_transform_tools(); });
}

/// What the selection chip says of the selected entity.
struct SelectionText final {
  char title[kEntityLabelSize] = {};
  char position[64] = {};
};

/// Fills `out` from the selected entity; false when there is none.
bool selection_text(SelectionText &out) noexcept {
  const runtime::Entity entity = selected_entity();
  runtime::World *world = editor_session().world;
  runtime::Transform transform{};
  if ((world == nullptr) || (entity == runtime::kInvalidEntity) ||
      !world->get_transform(entity, &transform)) {
    return false;
  }
  entity_display_label(*world, entity, out.title, sizeof(out.title));
  std::snprintf(out.position, sizeof(out.position), "%.2f, %.2f, %.2f",
                static_cast<double>(transform.position.x),
                static_cast<double>(transform.position.y),
                static_cast<double>(transform.position.z));
  return true;
}

/// The chip's two texts on one row, `titleWidth` of the title shown.
void draw_selection_text(const SelectionText &text, float titleWidth,
                         float inset, float gap) noexcept {
  const ImVec2 at = ImGui::GetCursorScreenPos();
  const float width =
      (inset * 2.0F) + titleWidth + gap + ImGui::CalcTextSize(text.position).x;
  ImGui::Dummy(ImVec2(width, ImGui::GetFrameHeight()));
  const float y = at.y + ImGui::GetStyle().FramePadding.y;
  // A pixel past the title's own width, so one that fits is never cut.
  const float titleMax = at.x + inset + titleWidth + 1.0F;
  push_title_font();
  ImGui::RenderTextEllipsis(
      ImGui::GetWindowDrawList(), ImVec2(at.x + inset, y),
      ImVec2(titleMax, y + ImGui::GetTextLineHeight() + editor_px(2.0F)),
      titleMax, text.title, nullptr, nullptr);
  pop_title_font();
  ImGui::PushStyleColor(ImGuiCol_Text,
                        theme_color_vec4(current_theme_tokens().textTertiary));
  ImGui::RenderText(ImVec2(at.x + inset + titleWidth + gap, y), text.position);
  ImGui::PopStyleColor();
}

/// The selected entity's name and position, read only, at the image's
/// bottom right: beside the view's settings, or above them where one row
/// does not hold both. A name too long for the row is cut.
void draw_selection_chip(const ImRect &image, const ImRect &settings,
                         float railRight) noexcept {
  SelectionText text{};
  if (!selection_text(text)) {
    return;
  }
  push_title_font();
  const float full = ImGui::CalcTextSize(text.title).x;
  pop_title_font();
  const float margin = overlay_margin();
  const float inset = editor_px(6.0F);
  const float gap = editor_px(8.0F);
  const float rest = ((overlay_padding() + inset) * 2.0F) + gap +
                     ImGui::CalcTextSize(text.position).x;
  const float right = image.Max.x - margin;
  const float beside = right - (settings.Max.x + margin);
  const bool above = (full + rest) > beside;
  const float room = above ? (right - (railRight + margin)) : beside;
  const float shown = std::min(full, room - rest);
  // Too little of the name to tell it by leaves the view to the scene.
  if (shown < std::min(full, ImGui::GetFontSize() * 2.0F)) {
    return;
  }
  const float bottom = above ? (settings.Min.y - margin) : settings.Max.y;
  const ImRect chip(ImVec2(right - shown - rest, bottom - glass_row_height()),
                    ImVec2(right, bottom));
  if (has_room(chip, image)) {
    static_cast<void>(glass_panel(chip.Min, [&]() noexcept {
      draw_selection_text(text, shown, inset, gap);
    }));
  }
}

/// The projection under the orientation gizmo, centred on `centreX` from
/// `top`: Persp or Ortho, switching on a click.
void draw_projection_chip(float centreX, float top) noexcept {
  const char *label = editor_session().editorCamera.orthographic
                          ? "Ortho###view_projection"
                          : "Persp###view_projection";
  const float width = segment_width(label) + (overlay_padding() * 2.0F);
  const ImVec2 min(centreX - (width * 0.5F), top);
  static_cast<void>(glass_panel(min, [&]() noexcept {
    bool on = false;
    if (segment_toggle(label, &on)) {
      static_cast<void>(run_editor_action(EditorAction::ToggleProjection));
    }
    char tooltip[96] = {};
    show_item_tooltip("%s", action_tooltip(tooltip, sizeof(tooltip),
                                           "Perspective or orthographic",
                                           EditorAction::ToggleProjection));
  }));
}

/// The orientation gizmo against the image's top right, with the
/// projection under it, where they stand clear of the other overlays.
/// Neither shows in a 2D view, whose direction and projection are fixed.
void draw_view_orientation(const ImRect &image) noexcept {
  EditorCamera &camera = editor_session().editorCamera;
  if (camera.view2D) {
    return;
  }
  const float margin = overlay_margin();
  const float radius = editor_px(36.0F);
  const ImVec2 centre(image.Max.x - margin - radius,
                      image.Min.y + margin + radius);
  const ImRect disc(ImVec2(centre.x - radius, centre.y - radius),
                    ImVec2(centre.x + radius, centre.y + radius));
  const float chipTop = disc.Max.y + editor_px(6.0F);
  if (!has_room(
          ImRect(disc.Min, ImVec2(disc.Max.x, chipTop + glass_row_height())),
          image)) {
    return;
  }
  static_cast<void>(draw_orientation_gizmo(camera, centre, radius));
  remember_overlay(disc);
  draw_projection_chip(centre.x, chipTop);
}

} // namespace

void draw_scene_overlays(ImVec2 imageMin, ImVec2 imageSize) noexcept {
  g_overlays.count = 0;
  if ((imageSize.x <= 0.0F) || (imageSize.y <= 0.0F)) {
    return;
  }
  const ImRect image(
      imageMin, ImVec2(imageMin.x + imageSize.x, imageMin.y + imageSize.y));
  ImGui::PushID("##scene_overlays");
  ImGui::PushStyleVar(ImGuiStyleVar_ItemSpacing,
                      ImVec2(editor_px(2.0F), editor_px(2.0F)));
  // In the order each keeps its place where the image is too small for all.
  const ImRect settings = draw_view_settings(image);
  const ImRect rail = draw_tool_rail(image);
  draw_view_orientation(image);
  draw_selection_chip(image, settings, rail.Max.x);
  ImGui::PopStyleVar();
  ImGui::PopID();
  editor_session().sceneStatsPos =
      ImVec2(rail.Max.x + overlay_margin(), image.Min.y + overlay_margin());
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
