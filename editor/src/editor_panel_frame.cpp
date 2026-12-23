// Implements the windows' frames: the canvas painted over the outside of
// each visible docked panel's corners, so a panel reads as a card whatever
// part of the dock space it fills, the mark on its front tab, and the shadow
// round each window that floats.

#include "editor_panel_frame.h"

#include "imgui_internal.h"

#include <algorithm>
#include <cmath>
#include <iterator>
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

/// Shows which of the leaf `node`'s tabs is in front: the labels behind it
/// are dimmed, and it is underlined, in the accent while its panel has the
/// keyboard. ImGui draws a tab in the colours its window had when the last
/// frame ended, so a label follows one frame behind.
void mark_front_tab(const ImGuiDockNode &node) noexcept {
  const ThemeTokens &t = current_theme_tokens();
  for (ImGuiWindow *window : node.Windows) {
    window->DockStyle.Colors[ImGuiWindowDockStyleCol_Text] = theme_color_u32(
        (window == node.VisibleWindow) ? t.text : t.textSecondary);
  }
  const ImGuiWindow *front = node.VisibleWindow;
  if ((front == nullptr) || front->Hidden || !front->DockTabIsVisible ||
      (front->LastFrameActive != ImGui::GetFrameCount())) {
    return;
  }
  const ImRect tab = front->DC.DockTabItemRect;
  const float inset = ImGui::GetStyle().FramePadding.x;
  const float thickness = editor_px(2.0F);
  front->DrawList->PushClipRect(node.Rect().Min, node.Rect().Max, false);
  front->DrawList->AddRectFilled(
      ImVec2(tab.Min.x + inset, tab.Max.y - thickness),
      ImVec2(tab.Max.x - inset, tab.Max.y),
      theme_color_u32(node.IsFocused ? current_accent_colors().base
                                     : t.hairlineStrong),
      thickness * 0.5F);
  front->DrawList->PopClipRect();
}

/// Calls `visit` with every visible leaf under `node`.
template <typename Visit>
void visit_leaves(const ImGuiDockNode *node, const Visit &visit) noexcept {
  if ((node == nullptr) || !node->IsVisible) {
    return;
  }
  if (node->IsLeafNode()) {
    visit(*node);
    return;
  }
  visit_leaves(node->ChildNodes[0], visit);
  visit_leaves(node->ChildNodes[1], visit);
}

/// A shadow's size: how far it reaches past the window's sides, how much
/// further down than up, as if the light were above, and how far under the
/// window it starts, so the window's softened edge lies over it.
struct ShadowSize final {
  float reach = 0.0F;
  float drop = 0.0F;
  float under = 0.0F;
};

/// One outline of the shadow, `out` of the way from the window's edge, 0,
/// to the shadow's, 1, and how dark the shadow is there.
struct ShadowOutline final {
  float out;
  float strength;
};

/// The square of what is left of the way out, which fades as a blurred edge
/// does; the darkness between two outlines is mixed.
constexpr ShadowOutline kShadowOutlines[] = {
    {0.0F, 1.0F}, {0.2F, 0.64F}, {0.45F, 0.3025F}, {0.7F, 0.09F}, {1.0F, 0.0F}};

constexpr int kCornerPoints = 7;
constexpr int kOutlinePoints = kCornerPoints * 4;

/// The points round a rounded rectangle, clockwise from its left edge's
/// top.
void outline_points(ImVec2 min, ImVec2 max, float radius,
                    ImVec2 (&out)[kOutlinePoints]) noexcept {
  const ImVec2 centres[4] = {ImVec2(min.x + radius, min.y + radius),
                             ImVec2(max.x - radius, min.y + radius),
                             ImVec2(max.x - radius, max.y - radius),
                             ImVec2(min.x + radius, max.y - radius)};
  constexpr float kQuarter = std::numbers::pi_v<float> * 0.5F;
  for (int i = 0; i < kOutlinePoints; ++i) {
    const int corner = i / kCornerPoints;
    const float along = static_cast<float>(i % kCornerPoints) /
                        static_cast<float>(kCornerPoints - 1);
    const float angle = kQuarter * (static_cast<float>(corner + 2) + along);
    out[i] = ImVec2(centres[corner].x + (std::cos(angle) * radius),
                    centres[corner].y + (std::sin(angle) * radius));
  }
}

/// Draws the shadow round `window` as bands between its outlines, black at
/// `opacity` where it meets the window. It is drawn last and its command
/// moved to the front of the window's list, under everything the window
/// drew, as ImGui does with the veil behind a dialog.
void draw_shadow(const ImGuiWindow &window, ShadowSize size,
                 float opacity) noexcept {
  constexpr int kOutlines = static_cast<int>(std::size(kShadowOutlines));
  ImDrawList *list = window.DrawList;
  const ImVec2 windowMax(window.Pos.x + window.Size.x,
                         window.Pos.y + window.Size.y);
  const ImVec2 white = ImGui::GetFontTexUvWhitePixel();
  list->PushClipRectFullScreen();
  // A command of its own: the clip rectangle alone could merge it with the
  // one before.
  list->AddDrawCmd();
  list->PrimReserve((kOutlines - 1) * kOutlinePoints * 6,
                    kOutlines * kOutlinePoints);
  const unsigned int first = list->_VtxCurrentIdx;
  for (const ShadowOutline &outline : kShadowOutlines) {
    const float side =
        (outline.out > 0.0F) ? (size.reach * outline.out) : -size.under;
    const float drop = size.drop * outline.out;
    ImVec2 points[kOutlinePoints];
    outline_points(ImVec2(window.Pos.x - side, window.Pos.y - (side - drop)),
                   ImVec2(windowMax.x + side, windowMax.y + side + drop),
                   std::max(window.WindowRounding + side, 0.0F), points);
    const ImU32 ink = ImGui::ColorConvertFloat4ToU32(
        ImVec4(0.0F, 0.0F, 0.0F, opacity * outline.strength));
    for (const ImVec2 &point : points) {
      list->PrimWriteVtx(point, white, ink);
    }
  }
  const auto corner = [&](int outline, int point) noexcept {
    return static_cast<ImDrawIdx>(
        first + static_cast<unsigned int>((outline * kOutlinePoints) +
                                          (point % kOutlinePoints)));
  };
  for (int band = 0; band < (kOutlines - 1); ++band) {
    for (int i = 0; i < kOutlinePoints; ++i) {
      list->PrimWriteIdx(corner(band, i));
      list->PrimWriteIdx(corner(band, i + 1));
      list->PrimWriteIdx(corner(band + 1, i + 1));
      list->PrimWriteIdx(corner(band, i));
      list->PrimWriteIdx(corner(band + 1, i + 1));
      list->PrimWriteIdx(corner(band + 1, i));
    }
  }
  const ImDrawCmd shadow = list->CmdBuffer.back();
  list->CmdBuffer.pop_back();
  list->CmdBuffer.push_front(shadow);
  // What is drawn next needs a command that starts at its own indices.
  list->AddDrawCmd();
  list->PopClipRect();
}

/// True for a window that lies over the others: a menu, a dialog, a tooltip
/// or one the author can move about. The bars, the dock space and the hub
/// stay where they are.
bool floats(const ImGuiWindow &window) noexcept {
  if (!window.Active || window.Hidden || (window.RootWindow != &window) ||
      window.DockIsActive) {
    return false;
  }
  constexpr ImGuiWindowFlags kPassing =
      ImGuiWindowFlags_Popup | ImGuiWindowFlags_Tooltip;
  return ((window.Flags & kPassing) != 0) ||
         ((window.Flags & ImGuiWindowFlags_NoMove) == 0);
}

} // namespace

void frame_docked_panels(ImGuiID dockspace) noexcept {
  const float radius = editor_px(kPanelRadius);
  const ImU32 ink = theme_color_u32(current_theme_tokens().canvas);
  visit_leaves(ImGui::DockBuilderGetNode(dockspace),
               [radius, ink](const ImGuiDockNode &node) noexcept {
                 round_node(node, radius, ink);
               });
}

void mark_front_tabs(ImGuiID dockspace) noexcept {
  visit_leaves(
      ImGui::DockBuilderGetNode(dockspace),
      [](const ImGuiDockNode &node) noexcept { mark_front_tab(node); });
}

void draw_window_shadows() noexcept {
  // The light theme's surfaces are bright enough that a faint shadow parts
  // them; the dark one's need most of a black one.
  const float opacity =
      (current_editor_theme() == EditorTheme::Dark) ? 0.45F : 0.17F;
  for (const ImGuiWindow *window : ImGui::GetCurrentContext()->Windows) {
    if (!floats(*window)) {
      continue;
    }
    // A menu or a tooltip lies closer over the panel than a window does.
    const bool close = ((window->Flags & (ImGuiWindowFlags_Popup |
                                          ImGuiWindowFlags_Tooltip)) != 0) &&
                       ((window->Flags & ImGuiWindowFlags_Modal) == 0);
    const float under = editor_px(2.0F);
    draw_shadow(*window,
                close ? ShadowSize{editor_px(16.0F), editor_px(5.0F), under}
                      : ShadowSize{editor_px(30.0F), editor_px(10.0F), under},
                opacity);
  }
}

} // namespace engine::editor
