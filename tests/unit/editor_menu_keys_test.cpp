// Verifies the keyboard in the editor's menus (editor_menu_keys.h) on a
// headless ImGui frame: Escape closes an open menu, the arrow keys and Enter
// choose a row of it, and with no menu open the same keys reach no panel.

#if defined(__clang__) && (defined(__x86_64__) || defined(__i386__)) &&        \
    !defined(__PRFCHWINTRIN_H)
#define __PRFCHWINTRIN_H // NOLINT(bugprone-reserved-identifier)
#endif

#include "imgui.h"
#include "imgui_internal.h"

#include <initializer_list>

#include "../test_harness.h"
#include "editor_menu_keys.h"

namespace {

engine::tests::TestContext g_tests;

constexpr const char *kRows[] = {"First", "Second", "Third"};
constexpr int kNoRow = -1;

/// What one frame of the panel and its menu saw.
struct Seen final {
  bool panelPressed = false;
  bool menuShown = false;
  int chosen = kNoRow;
};

/// One frame of a panel that holds a button and a menu; `open` opens the
/// menu, as a click on a "..." button does.
Seen menu_frame(bool open = false) {
  Seen seen{};
  engine::editor::update_menu_keys();
  ImGui::NewFrame();
  ImGui::SetNextWindowPos(ImVec2(0.0F, 0.0F));
  ImGui::SetNextWindowSize(ImVec2(400.0F, 300.0F));
  ImGui::Begin("Panel");
  seen.panelPressed = ImGui::Button("Panel button");
  if (open) {
    ImGui::OpenPopup("menu");
  }
  if (ImGui::BeginPopup("menu")) {
    seen.menuShown = true;
    for (int i = 0; i < 3; ++i) {
      if (ImGui::MenuItem(kRows[i])) {
        seen.chosen = i;
      }
    }
    ImGui::EndPopup();
  }
  ImGui::End();
  ImGui::Render();
  return seen;
}

/// Presses and releases `key`. Returns what the two frames saw: a press in
/// either, a row chosen in either, and whether the menu is shown after.
Seen press(ImGuiKey key) {
  ImGui::GetIO().AddKeyEvent(key, true);
  Seen seen = menu_frame();
  ImGui::GetIO().AddKeyEvent(key, false);
  const Seen after = menu_frame();
  seen.panelPressed = seen.panelPressed || after.panelPressed;
  seen.chosen = (after.chosen != kNoRow) ? after.chosen : seen.chosen;
  seen.menuShown = after.menuShown;
  return seen;
}

void open_menu() {
  static_cast<void>(menu_frame(true));
  static_cast<void>(menu_frame());
}

void check_escape() {
  open_menu();
  g_tests.check(menu_frame().menuShown, "a menu stays open until answered");
  const Seen seen = press(ImGuiKey_Escape);
  g_tests.check(!seen.menuShown && (seen.chosen == kNoRow),
                "Escape closes it and chooses nothing");
}

void check_arrows() {
  open_menu();
  static_cast<void>(press(ImGuiKey_DownArrow));
  static_cast<void>(press(ImGuiKey_DownArrow));
  const Seen seen = press(ImGuiKey_Enter);
  g_tests.check(seen.chosen == 2, "the arrows move and Enter chooses");
  g_tests.check(!menu_frame().menuShown, "a chosen row closes the menu");
}

void check_no_menu() {
  static_cast<void>(menu_frame());
  g_tests.check(!ImGui::GetCurrentContext()->NavCursorVisible,
                "no outline is left on the panel once the menu is gone");
  bool pressed = false;
  for (const ImGuiKey key :
       {ImGuiKey_DownArrow, ImGuiKey_Enter, ImGuiKey_Space}) {
    pressed = press(key).panelPressed || pressed;
  }
  g_tests.check(!pressed, "with no menu open the keys press nothing");
}

} // namespace

int main() {
  IMGUI_CHECKVERSION();
  ImGui::CreateContext();
  ImGuiIO &io = ImGui::GetIO();
  io.DisplaySize = ImVec2(800.0F, 600.0F);
  io.DeltaTime = 1.0F / 60.0F;
  io.IniFilename = nullptr;
  unsigned char *pixels = nullptr;
  int width = 0;
  int height = 0;
  io.Fonts->GetTexDataAsRGBA32(&pixels, &width, &height);
  static_cast<void>(menu_frame());
  check_escape();
  check_arrows();
  check_no_menu();
  ImGui::DestroyContext();
  return g_tests.finish("editor_menu_keys");
}
