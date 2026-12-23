// Verifies the windows' frames (editor_panel_frame.h) on a headless ImGui
// frame with docking: the canvas is painted at the corners of each visible
// docked panel, on that panel's own draw list and inside its dock node, and
// nothing is painted for a panel hidden behind another's tab; the tab in
// front is underlined, in the accent where its panel has the keyboard, and
// the label behind it is quieter; a window that
// floats and an open menu stand on a shadow that starts at their edge, lies
// under what they draw and fades out, and a docked panel has none.

#if defined(__clang__) && (defined(__x86_64__) || defined(__i386__)) &&        \
    !defined(__PRFCHWINTRIN_H)
#define __PRFCHWINTRIN_H // NOLINT(bugprone-reserved-identifier)
#endif

#include "imgui.h"
#include "imgui_internal.h"

#include <initializer_list>

#include "../test_harness.h"
#include "editor_panel_frame.h"
#include "editor_theme.h"
#include "engine/core/cvar.h"
#include "engine/core/logging.h"

namespace {

engine::tests::TestContext g_tests;

/// How many vertices each of the three panels' draw lists holds.
struct PanelVertices final {
  int shown = 0;
  int hidden = 0;
  int right = 0;
};

ImGuiID g_dockspace = 0U;

/// Docks "Shown" and "Hidden" as tabs on the left, "Shown" in front, and
/// "Right" beside them, once.
void lay_out(ImGuiID dockspace) {
  ImGui::DockBuilderRemoveNode(dockspace);
  ImGui::DockBuilderAddNode(dockspace, ImGuiDockNodeFlags_DockSpace);
  ImGui::DockBuilderSetNodeSize(dockspace, ImVec2(800.0F, 600.0F));
  ImGuiID left = 0U;
  ImGuiID right = 0U;
  ImGui::DockBuilderSplitNode(dockspace, ImGuiDir_Left, 0.4F, &left, &right);
  ImGui::DockBuilderDockWindow("Shown", left);
  ImGui::DockBuilderDockWindow("Hidden", left);
  ImGui::DockBuilderDockWindow("Right", right);
  ImGui::DockBuilderFinish(dockspace);
}

/// Draws the dock space and its three panels.
void draw_panels() {
  ImGui::SetNextWindowPos(ImVec2(0.0F, 0.0F));
  ImGui::SetNextWindowSize(ImVec2(800.0F, 600.0F));
  ImGui::Begin("Host", nullptr,
               ImGuiWindowFlags_NoTitleBar | ImGuiWindowFlags_NoDocking |
                   ImGuiWindowFlags_NoMove);
  g_dockspace = ImGui::GetID("Dock");
  if (ImGui::DockBuilderGetNode(g_dockspace) == nullptr) {
    lay_out(g_dockspace);
  }
  ImGui::DockSpace(g_dockspace);
  ImGui::End();
  // A node first shows the window that begins first in it.
  for (const char *name : {"Shown", "Hidden", "Right"}) {
    ImGui::Begin(name);
    ImGui::TextUnformatted(name);
    ImGui::End();
  }
}

/// How many vertices `name`'s draw list holds; -1 for no such window.
int vertices_of(const char *name) {
  const ImGuiWindow *window = ImGui::FindWindowByName(name);
  return (window != nullptr) ? window->DrawList->VtxBuffer.Size : -1;
}

/// One frame of the dock space and its three panels; when `round` is set,
/// the panels' corners are rounded after them. Returns the vertex counts
/// before rounding in `before` and after it.
PanelVertices panel_frame(bool round, PanelVertices *before) {
  ImGui::NewFrame();
  draw_panels();
  const auto count = []() {
    return PanelVertices{vertices_of("Shown"), vertices_of("Hidden"),
                         vertices_of("Right")};
  };
  *before = count();
  if (round) {
    engine::editor::frame_docked_panels(g_dockspace);
  }
  const PanelVertices after = count();
  ImGui::Render();
  return after;
}

/// True when `name`'s draw list gained vertices from `from` on and every
/// one has the canvas's colour.
bool painted_canvas(const char *name, int from) {
  const ImGuiWindow *window = ImGui::FindWindowByName(name);
  if (window == nullptr) {
    return false;
  }
  const ImU32 canvas = engine::editor::theme_color_u32(
                           engine::editor::current_theme_tokens().canvas) &
                       ~IM_COL32_A_MASK;
  const ImDrawList &list = *window->DrawList;
  for (int i = from; i < list.VtxBuffer.Size; ++i) {
    if ((list.VtxBuffer[i].col & ~IM_COL32_A_MASK) != canvas) {
      return false;
    }
  }
  return list.VtxBuffer.Size > from;
}

/// True when one of `name`'s draw commands is clipped to its dock node.
bool clipped_to_node(const char *name) {
  const ImGuiWindow *window = ImGui::FindWindowByName(name);
  if ((window == nullptr) || (window->DockNode == nullptr)) {
    return false;
  }
  const ImGuiDockNode &node = *window->DockNode;
  for (const ImDrawCmd &cmd : window->DrawList->CmdBuffer) {
    if ((cmd.ClipRect.x == node.Pos.x) && (cmd.ClipRect.y == node.Pos.y) &&
        (cmd.ClipRect.z == node.Pos.x + node.Size.x) &&
        (cmd.ClipRect.w == node.Pos.y + node.Size.y)) {
      return true;
    }
  }
  return false;
}

/// Whether `name`'s draw list holds a vertex of `color` from `from` on.
bool painted(const char *name, int from, ImU32 color) {
  const ImGuiWindow *window = ImGui::FindWindowByName(name);
  for (int i = from;
       (window != nullptr) && (i < window->DrawList->VtxBuffer.Size); ++i) {
    if (window->DrawList->VtxBuffer[i].col == color) {
      return true;
    }
  }
  return false;
}

ImU32 tab_label(const char *name) {
  const ImGuiWindow *window = ImGui::FindWindowByName(name);
  return (window != nullptr)
             ? window->DockStyle.Colors[ImGuiWindowDockStyleCol_Text]
             : 0U;
}

/// The mark that says which tab is in front, and which panel has the
/// keyboard, `Right` here.
void check_front_tabs() {
  using namespace engine::editor;
  PanelVertices before{};
  ImGui::SetWindowFocus("Right");
  static_cast<void>(panel_frame(false, &before));
  static_cast<void>(panel_frame(false, &before));
  ImGui::NewFrame();
  draw_panels();
  const PanelVertices from{vertices_of("Shown"), vertices_of("Hidden"),
                           vertices_of("Right")};
  mark_front_tabs(g_dockspace);
  const ImU32 accent = theme_color_u32(current_accent_colors().base);
  g_tests.check((vertices_of("Shown") > from.shown) &&
                    (vertices_of("Hidden") == from.hidden),
                "the tab in front is underlined, the one behind it is not");
  g_tests.check(painted("Right", from.right, accent) &&
                    !painted("Shown", from.shown, accent),
                "in the accent where the panel has the keyboard");
  g_tests.check(
      (tab_label("Shown") == theme_color_u32(current_theme_tokens().text)) &&
          (tab_label("Hidden") ==
           theme_color_u32(current_theme_tokens().textSecondary)),
      "and the label behind it is quieter");
  ImGui::Render();
}

void check_corners() {
  PanelVertices before{};
  for (int i = 0; i < 4; ++i) {
    static_cast<void>(panel_frame(false, &before));
  }
  const PanelVertices after = panel_frame(true, &before);
  g_tests.check((after.shown > before.shown) && (after.right > before.right),
                "the corners of each visible panel are painted");
  g_tests.check(after.hidden == before.hidden,
                "a panel behind another's tab is left alone");
  g_tests.check(painted_canvas("Shown", before.shown) &&
                    painted_canvas("Right", before.right),
                "in the canvas's colour, on the panel's own draw list");
  g_tests.check(clipped_to_node("Shown") && clipped_to_node("Right"),
                "clipped to the panel's dock node");
}

/// Draws the panels, a window that floats over them and, over that, a menu,
/// which `open` opens. Returns the menu's window, or null before it is
/// placed.
const ImGuiWindow *draw_floating(bool open) {
  draw_panels();
  ImGui::SetNextWindowPos(ImVec2(300.0F, 200.0F));
  ImGui::SetNextWindowSize(ImVec2(200.0F, 150.0F));
  ImGui::Begin("Float");
  if (open) {
    ImGui::OpenPopup("menu");
  }
  const ImGuiWindow *menu = nullptr;
  if (ImGui::BeginPopup("menu")) {
    ImGui::TextUnformatted("A row");
    menu = ImGui::GetCurrentWindow();
    ImGui::EndPopup();
  }
  ImGui::End();
  return menu;
}

/// True when what `window`'s draw list gained from vertex `from` on is a
/// shadow: black, outside the window but for its rounded edge, darkest
/// where it starts and gone where it ends.
bool is_shadow(const ImGuiWindow &window, int from) {
  const ImVector<ImDrawVert> &all = window.DrawList->VtxBuffer;
  if (all.Size <= from) {
    return false;
  }
  const auto alpha = [&](int i) {
    return (all[i].col & IM_COL32_A_MASK) >> IM_COL32_A_SHIFT;
  };
  // It starts two pixels under the window's edge, and the corners' arcs lie
  // inside the window's rectangle, never further in than their radius.
  constexpr float kUnder = 2.0F;
  const float corner = window.WindowRounding;
  ImRect inside(window.Pos, ImVec2(window.Pos.x + window.Size.x,
                                   window.Pos.y + window.Size.y));
  inside.Expand(-(corner + kUnder + 0.5F));
  for (int i = from; i < all.Size; ++i) {
    if (((all[i].col & ~IM_COL32_A_MASK) != 0U) || (alpha(i) > alpha(from)) ||
        inside.Contains(all[i].pos)) {
      return false;
    }
  }
  return (alpha(from) > 0U) && (alpha(all.Size - 1) == 0U);
}

/// True when `window`'s list draws the indices from `from` on before any
/// other, so everything else the window drew covers them, and draws every
/// index once.
bool drawn_first(const ImGuiWindow &window, int from) {
  const ImDrawList &list = *window.DrawList;
  unsigned int drawn = 0U;
  for (const ImDrawCmd &cmd : list.CmdBuffer) {
    drawn += cmd.ElemCount;
  }
  return (list.CmdBuffer.Size > 1) &&
         (list.CmdBuffer[0].IdxOffset == static_cast<unsigned int>(from)) &&
         (list.CmdBuffer[0].ElemCount ==
          static_cast<unsigned int>(list.IdxBuffer.Size - from)) &&
         (drawn == static_cast<unsigned int>(list.IdxBuffer.Size));
}

void check_shadows() {
  for (int i = 0; i < 4; ++i) {
    ImGui::NewFrame();
    static_cast<void>(draw_floating(i == 0));
    ImGui::Render();
  }
  ImGui::NewFrame();
  const ImGuiWindow *menu = draw_floating(false);
  const ImGuiWindow *floating = ImGui::FindWindowByName("Float");
  if ((menu == nullptr) || (floating == nullptr)) {
    ImGui::Render();
    g_tests.check(false, "the floating window and its menu are open");
    return;
  }
  const int docked = vertices_of("Shown");
  const int host = vertices_of("Host");
  const int floatingBefore = floating->DrawList->VtxBuffer.Size;
  const int menuBefore = menu->DrawList->VtxBuffer.Size;
  const int floatingIndices = floating->DrawList->IdxBuffer.Size;
  const int menuIndices = menu->DrawList->IdxBuffer.Size;
  engine::editor::draw_window_shadows();
  g_tests.check(is_shadow(*floating, floatingBefore),
                "a window that floats stands on a shadow");
  g_tests.check(is_shadow(*menu, menuBefore), "so does an open menu");
  g_tests.check(drawn_first(*floating, floatingIndices) &&
                    drawn_first(*menu, menuIndices),
                "the shadow lies under what the window drew");
  g_tests.check((vertices_of("Shown") == docked) &&
                    (vertices_of("Right") > 0) && (vertices_of("Host") == host),
                "a docked panel and the dock space have none");
  ImGui::Render();
}

} // namespace

int main() {
  static_cast<void>(engine::core::initialize_logging());
  if (!engine::core::initialize_cvars()) {
    return 96;
  }
  IMGUI_CHECKVERSION();
  ImGui::CreateContext();
  ImGuiIO &io = ImGui::GetIO();
  io.ConfigFlags |= ImGuiConfigFlags_DockingEnable;
  io.DisplaySize = ImVec2(800.0F, 600.0F);
  io.DeltaTime = 1.0F / 60.0F;
  io.IniFilename = nullptr;
  unsigned char *pixels = nullptr;
  int width = 0;
  int height = 0;
  io.Fonts->GetTexDataAsRGBA32(&pixels, &width, &height);
  engine::editor::register_editor_theme();
  engine::editor::paint_editor_theme();
  check_corners();
  check_front_tabs();
  check_shadows();
  ImGui::DestroyContext();
  engine::core::shutdown_cvars();
  engine::core::shutdown_logging();
  return g_tests.finish("editor_panel_frame");
}
