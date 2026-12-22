// Implements the Layer Collision Matrix (editor_layer_matrix.h). The boxes
// and the column names above them are a child window, which scrolls when
// there are more than the page is wide; the row names stand beside it.

#include "editor_layer_matrix.h"

#include "imgui.h"
#include "imgui_internal.h"

#include <algorithm>
#include <cmath>
#include <cstdint>
#include <cstdio>

#include "editor_facet_controls.h"
#include "editor_facet_properties.h"
#include "editor_facet_tooltip.h"
#include "editor_session.h"
#include "editor_theme.h"

namespace engine::editor {

namespace {

constexpr int kMostLayers = static_cast<int>(content::kMaxCollisionLayers);

/// The layers the matrix shows, and its measures in pixels. Its columns run
/// from the highest layer down, so a row's boxes start at the left and
/// each pair has one box.
struct MatrixPlan final {
  std::uint32_t layers[kMostLayers] = {};
  int count = 0;
  /// From one box to the next.
  float pitch = 0.0F;
  /// The room of the row names, and as much above the boxes for the column
  /// names, which read upward.
  float names = 0.0F;
  /// The pair under the pointer; -1 for none.
  int row = -1;
  int column = -1;

  /// How many boxes row `r` has.
  int boxes(int r) const noexcept { return count - r; }
  std::uint32_t row_layer(int r) const noexcept { return layers[r]; }
  std::uint32_t column_layer(int c) const noexcept {
    return layers[count - 1 - c];
  }
};

/// The name a layer goes by: its draft name, else "Layer N", written into
/// `scratch`.
const char *layer_label(const content::ProjectCollisionLayers &layers,
                        std::uint32_t bit, char (&scratch)[24]) noexcept {
  if (layers.names[bit][0] != '\0') {
    return layers.names[bit];
  }
  std::snprintf(scratch, sizeof(scratch), "Layer %u", bit);
  return scratch;
}

float name_gap() noexcept { return editor_px(8.0F); }

MatrixPlan plan_matrix(const content::ProjectCollisionLayers &layers) noexcept {
  MatrixPlan plan{};
  float widest = 0.0F;
  for (std::uint32_t bit = 0U; bit < content::kMaxCollisionLayers; ++bit) {
    if ((layers.names[bit][0] == '\0') &&
        (layers.collides[bit] == 0xFFFFFFFFU)) {
      continue;
    }
    plan.layers[plan.count++] = bit;
    char scratch[24] = {};
    widest = std::max(widest,
                      ImGui::CalcTextSize(layer_label(layers, bit, scratch)).x);
  }
  plan.pitch = ImGui::GetFrameHeight() + editor_px(3.0F);
  plan.names = std::ceil(std::min(widest, editor_px(150.0F))) + name_gap();
  return plan;
}

/// Finds the pair under the pointer, the first box at `boxes`.
void point_at_pair(MatrixPlan *plan, ImVec2 boxes) noexcept {
  // While a box is held too, so its names stay lit through a click.
  if (!ImGui::IsWindowHovered(ImGuiHoveredFlags_AllowWhenBlockedByActiveItem)) {
    return;
  }
  const ImVec2 at = ImGui::GetMousePos();
  const int row = static_cast<int>(std::floor((at.y - boxes.y) / plan->pitch));
  const int column =
      static_cast<int>(std::floor((at.x - boxes.x) / plan->pitch));
  if ((row >= 0) && (row < plan->count) && (column >= 0) &&
      (column < plan->boxes(row))) {
    plan->row = row;
    plan->column = column;
  }
}

/// A band behind the pointed pair's row and column, from each name to the
/// box, `boxes` being the first box.
void draw_pointed_bands(const MatrixPlan &plan, ImVec2 boxes) noexcept {
  if (plan.row < 0) {
    return;
  }
  const ImU32 color = theme_color_u32(current_theme_tokens().hover);
  const float left = boxes.x + (static_cast<float>(plan.column) * plan.pitch);
  const float top = boxes.y + (static_cast<float>(plan.row) * plan.pitch);
  ImDrawList *list = ImGui::GetWindowDrawList();
  list->AddRectFilled(ImVec2(boxes.x, top),
                      ImVec2(left + plan.pitch, top + plan.pitch), color);
  list->AddRectFilled(ImVec2(left, boxes.y - plan.names),
                      ImVec2(left + plan.pitch, top + plan.pitch), color);
}

/// Draws `text` reading upward from `foot`, the corner its first letter
/// starts at, cut to `room` pixels.
void draw_upward_text(const char *text, ImVec2 foot, float room,
                      const ImVec4 &color) noexcept {
  ImGuiWindow *window = ImGui::GetCurrentWindow();
  // Written flat where the window's clip rectangle lets every letter
  // through, then turned about its corner to where it belongs.
  const ImVec2 flat = window->ClipRect.Min;
  const int first = window->DrawList->VtxBuffer.Size;
  static_cast<void>(draw_cut_text(text, nullptr, flat, flat.x + room, color));
  ImGui::ShadeVertsTransformPos(window->DrawList, first,
                                window->DrawList->VtxBuffer.Size, flat, 0.0F,
                                -1.0F, foot);
}

ImVec4 name_color(bool pointed) noexcept {
  const ThemeTokens &t = current_theme_tokens();
  return theme_color_vec4(pointed ? t.text : t.textSecondary);
}

void draw_column_names(const content::ProjectCollisionLayers &layers,
                       const MatrixPlan &plan, ImVec2 boxes) noexcept {
  const float inset = std::round((plan.pitch - ImGui::GetFontSize()) * 0.5F);
  for (int c = 0; c < plan.count; ++c) {
    char scratch[24] = {};
    const ImVec2 foot(boxes.x + (static_cast<float>(c) * plan.pitch) + inset,
                      boxes.y - editor_px(4.0F));
    draw_upward_text(layer_label(layers, plan.column_layer(c), scratch), foot,
                     plan.names - name_gap(), name_color(c == plan.column));
  }
}

void draw_row_names(const content::ProjectCollisionLayers &layers,
                    const MatrixPlan &plan, ImVec2 at) noexcept {
  const float inset = std::round((plan.pitch - ImGui::GetFontSize()) * 0.5F);
  for (int r = 0; r < plan.count; ++r) {
    char scratch[24] = {};
    const ImVec2 place(at.x,
                       at.y + (static_cast<float>(r) * plan.pitch) + inset);
    static_cast<void>(draw_cut_text(
        layer_label(layers, plan.row_layer(r), scratch), nullptr, place,
        at.x + plan.names - name_gap(), name_color(r == plan.row)));
  }
}

/// The box that says whether the layers of row `r` and column `c` collide.
void draw_pair(content::ProjectCollisionLayers &layers, const MatrixPlan &plan,
               int r, int c) noexcept {
  const std::uint32_t row = plan.row_layer(r);
  const std::uint32_t column = plan.column_layer(c);
  bool collide = (layers.collides[row] & (1U << column)) != 0U;
  ImGui::PushID((r * kMostLayers) + c);
  if (ImGui::Checkbox("##pair", &collide)) {
    content::set_collision_layer_pair(&layers, row, column, collide);
  }
  ImGui::PopID();
  char first[24] = {};
  char second[24] = {};
  show_item_tooltip(
      collide ? "%s and %s collide." : "%s and %s pass through each other.",
      layer_label(layers, row, first), layer_label(layers, column, second));
}

/// The part that scrolls: the column names and, under them, the boxes.
void draw_pairs(content::ProjectCollisionLayers &layers,
                MatrixPlan *plan) noexcept {
  const ImVec2 corner = ImGui::GetCursorScreenPos();
  const ImVec2 boxes(corner.x, corner.y + plan->names);
  point_at_pair(plan, boxes);
  draw_pointed_bands(*plan, boxes);
  draw_column_names(layers, *plan, boxes);
  const float inset =
      std::round((plan->pitch - ImGui::GetFrameHeight()) * 0.5F);
  for (int r = 0; r < plan->count; ++r) {
    for (int c = 0; c < plan->boxes(r); ++c) {
      ImGui::SetCursorScreenPos(
          ImVec2(boxes.x + (static_cast<float>(c) * plan->pitch) + inset,
                 boxes.y + (static_cast<float>(r) * plan->pitch) + inset));
      draw_pair(layers, *plan, r, c);
    }
  }
  // The whole of it, for the sideways scroll.
  ImGui::SetCursorScreenPos(corner);
  const float side = static_cast<float>(plan->count) * plan->pitch;
  ImGui::Dummy(ImVec2(side, plan->names + side));
}

} // namespace

void draw_layer_matrix(content::ProjectCollisionLayers &layers) noexcept {
  MatrixPlan plan = plan_matrix(layers);
  if (plan.count == 0) {
    quiet_note("Name a layer to choose which layers it collides with.");
    return;
  }
  begin_card();
  const ImVec2 at = ImGui::GetCursorScreenPos();
  const float side = static_cast<float>(plan.count) * plan.pitch;
  const bool scrolls = side > (ImGui::GetContentRegionAvail().x - plan.names);
  const float height =
      plan.names + side + (scrolls ? ImGui::GetStyle().ScrollbarSize : 0.0F);
  ImGui::SetCursorScreenPos(ImVec2(at.x + plan.names, at.y));
  if (ImGui::BeginChild("##layer_matrix", ImVec2(0.0F, height),
                        ImGuiChildFlags_None,
                        ImGuiWindowFlags_HorizontalScrollbar)) {
    draw_pairs(layers, &plan);
  }
  ImGui::EndChild();
  draw_row_names(layers, plan, ImVec2(at.x, at.y + plan.names));
  end_card();
}

} // namespace engine::editor
