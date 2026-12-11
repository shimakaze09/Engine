// Verifies the docked panels' frame (editor_panel_frame.h) on a headless
// ImGui frame with docking: the canvas is painted at the corners of each
// visible docked panel, on that panel's own draw list and inside its dock
// node, and nothing is painted for a panel hidden behind another's tab.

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

/// One frame of the dock space and its three panels; when `round` is set,
/// the panels' corners are rounded after them. Returns the vertex counts
/// before rounding in `before` and after it.
PanelVertices panel_frame(bool round, PanelVertices *before) {
  ImGui::NewFrame();
  ImGui::SetNextWindowPos(ImVec2(0.0F, 0.0F));
  ImGui::SetNextWindowSize(ImVec2(800.0F, 600.0F));
  ImGui::Begin("Host", nullptr,
               ImGuiWindowFlags_NoTitleBar | ImGuiWindowFlags_NoDocking);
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
  const auto count = [](const char *name) {
    const ImGuiWindow *window = ImGui::FindWindowByName(name);
    return (window != nullptr) ? window->DrawList->VtxBuffer.Size : -1;
  };
  *before = PanelVertices{count("Shown"), count("Hidden"), count("Right")};
  if (round) {
    engine::editor::round_docked_panels(g_dockspace);
  }
  const PanelVertices after{count("Shown"), count("Hidden"), count("Right")};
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
  ImGui::DestroyContext();
  engine::core::shutdown_cvars();
  engine::core::shutdown_logging();
  return g_tests.finish("editor_panel_frame");
}
