// Implements the docked panels' frame: the canvas painted over the outside
// of each visible panel's corners, so a panel reads as a card whatever
// part of the dock space it fills.

#include "editor_panel_frame.h"

#include "imgui_internal.h"

#include <cmath>
#include <numbers>

#include "editor_session.h"
#include "editor_theme.h"

namespace engine::editor {

namespace {

/// The panel's corner radius at scale 1, the card radius of Facet's
/// concentric corners.
constexpr float kPanelRadius = 12.0F;

/// Covers the outside of the rounded corner at `corner` with `ink`:
/// `inward` points from the corner into the panel along each axis (+1 or
/// -1), and the arc of `radius` is centred that far inside it.
void paint_fillet(ImDrawList *list, ImVec2 corner, ImVec2 inward,
                  float radius, ImU32 ink) noexcept {
  const ImVec2 centre(corner.x + (inward.x * radius),
                      corner.y + (inward.y * radius));
  const float from = std::atan2(0.0F, -inward.x);
  float to = std::atan2(-inward.y, 0.0F);
  // The quarter turn between the two edges, never the three-quarter one.
  if ((to - from) > std::numbers::pi_v<float>) {
    to -= 2.0F * std::numbers::pi_v<float>;
  } else if ((from - to) > std::numbers::pi_v<float>) {
    to += 2.0F * std::numbers::pi_v<float>;
  }
  // A band from the arc out past the corner, `radius` times root two from
  // the centre, covers everything outside the arc in the corner's square;
  // what it reaches beyond the panel the clip rectangle cuts away.
  const float band = (radius * (std::numbers::sqrt2_v<float> - 1.0F)) + 2.0F;
  list->PathArcTo(centre, radius + (band * 0.5F), from, to);
  list->PathStroke(ink, ImDrawFlags_None, band);
}

/// Paints the four fillets of the leaf `node` on the draw list of the
/// window it shows.
void round_node(const ImGuiDockNode &node, float radius, ImU32 ink) noexcept {
  ImGuiWindow *window = node.VisibleWindow;
  if ((window == nullptr) || (window->DrawList == nullptr) ||
      window->Hidden || (window->LastFrameActive != ImGui::GetFrameCount())) {
    return;
  }
  ImDrawList *list = window->DrawList;
  const ImVec2 min = node.Pos;
  const ImVec2 max(node.Pos.x + node.Size.x, node.Pos.y + node.Size.y);
  list->PushClipRect(min, max, false);
  paint_fillet(list, min, ImVec2(1.0F, 1.0F), radius, ink);
  paint_fillet(list, ImVec2(max.x, min.y), ImVec2(-1.0F, 1.0F), radius, ink);
  paint_fillet(list, ImVec2(min.x, max.y), ImVec2(1.0F, -1.0F), radius, ink);
  paint_fillet(list, max, ImVec2(-1.0F, -1.0F), radius, ink);
  list->PopClipRect();
}

/// Rounds every visible leaf under `node`.
void round_tree(const ImGuiDockNode *node, float radius, ImU32 ink) noexcept {
  if ((node == nullptr) || !node->IsVisible) {
    return;
  }
  if (node->IsLeafNode()) {
    round_node(*node, radius, ink);
    return;
  }
  round_tree(node->ChildNodes[0], radius, ink);
  round_tree(node->ChildNodes[1], radius, ink);
}

} // namespace

void round_docked_panels(ImGuiID dockspace) noexcept {
  round_tree(ImGui::DockBuilderGetNode(dockspace), editor_px(kPanelRadius),
             theme_color_u32(current_theme_tokens().canvas));
}

} // namespace engine::editor
