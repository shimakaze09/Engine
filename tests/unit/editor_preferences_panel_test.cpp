// Verifies the Preferences window (editor/src/editor_preferences.h) on
// headless ImGui frames: it opens on its Appearance page, its pages are
// listed down its left side and a click on one shows that page, and a
// click on the Light theme's card makes Light the theme.

#if defined(__clang__) && (defined(__x86_64__) || defined(__i386__)) &&        \
    !defined(__PRFCHWINTRIN_H)
#define __PRFCHWINTRIN_H // NOLINT(bugprone-reserved-identifier)
#endif

#include "imgui.h"
#include "imgui_internal.h"

#include <cstring>
#include <string>

#include "../test_harness.h"
#include "editor_preferences.h"
#include "editor_theme.h"
#include "editor_window_frame.h"
#include "engine/core/cvar.h"
#include "engine/core/logging.h"

namespace {

using namespace engine::editor;

engine::tests::TestContext g_tests;

/// One frame of the open window; its text, as ImGui's log reads it.
std::string frame() noexcept {
  ImGui::NewFrame();
  ImGui::LogToBuffer();
  ImGui::SetNextWindowPos(ImVec2(0.0F, 0.0F));
  draw_editor_preferences_panel();
  const std::string text = GImGui->LogBuffer.c_str();
  ImGui::LogFinish();
  ImGui::Render();
  return text;
}

/// The child window of Preferences whose name starts with `child`.
ImGuiWindow *child_window(const char *child) noexcept {
  std::string prefix = "Preferences/";
  prefix += child;
  for (ImGuiWindow *window : GImGui->Windows) {
    if (std::strncmp(window->Name, prefix.c_str(), prefix.size()) == 0) {
      return window;
    }
  }
  return nullptr;
}

/// Where the item `id` of child `child` is, found by hovering across it;
/// (-1, -1) when no point hovers it.
ImVec2 find_in(const char *child, const char *id) noexcept {
  ImGuiWindow *window = child_window(child);
  if (window == nullptr) {
    return ImVec2(-1.0F, -1.0F);
  }
  const ImGuiID target = window->GetID(id);
  const ImVec2 min = window->Pos;
  const ImVec2 size = window->Size;
  for (float y = min.y; y < min.y + size.y; y += 6.0F) {
    for (float x = min.x; x < min.x + size.x; x += 12.0F) {
      ImGui::GetIO().AddMousePosEvent(x, y);
      static_cast<void>(frame());
      if (GImGui->HoveredId == target) {
        return ImVec2(x, y);
      }
    }
  }
  return ImVec2(-1.0F, -1.0F);
}

void click(ImVec2 at) noexcept {
  ImGuiIO &io = ImGui::GetIO();
  io.AddMousePosEvent(at.x, at.y);
  static_cast<void>(frame());
  io.AddMouseButtonEvent(ImGuiMouseButton_Left, true);
  static_cast<void>(frame());
  io.AddMouseButtonEvent(ImGuiMouseButton_Left, false);
  static_cast<void>(frame());
  io.AddMousePosEvent(-100.0F, -100.0F);
  static_cast<void>(frame());
}

void check_pages() noexcept {
  static_cast<void>(frame());
  const std::string first = frame();
  g_tests.check((first.find("Appearance") != std::string::npos) &&
                    (first.find("Dark") != std::string::npos) &&
                    (first.find("Light") != std::string::npos),
                "Preferences opens on Appearance with the theme cards");
  const ImVec2 light = find_in("##preferences_page_", "Light");
  g_tests.check(light.x >= 0.0F, "the Light theme is a card");
  click(light);
  g_tests.check(
      std::strcmp(engine::core::cvar_get_string("editor.theme", ""), "light") ==
          0,
      "clicking the Light card makes Light the theme");
  const ImVec2 keyboard = find_in("##preferences_pages_", "###page_Keyboard");
  g_tests.check(keyboard.x >= 0.0F, "Keyboard is listed with the pages");
  const std::string before = frame();
  click(keyboard);
  const std::string after = frame();
  g_tests.check((before.find("Restore defaults") == std::string::npos) &&
                    (after.find("Restore defaults") != std::string::npos),
                "a click on Keyboard shows the Keyboard page");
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
  io.DisplaySize = ImVec2(1280.0F, 720.0F);
  io.DeltaTime = 1.0F / 60.0F;
  io.IniFilename = nullptr;
  io.ConfigInputTrickleEventQueue = false;
  unsigned char *pixels = nullptr;
  int width = 0;
  int height = 0;
  io.Fonts->GetTexDataAsRGBA32(&pixels, &width, &height);
  register_editor_preferences();
  register_editor_theme();
  register_window_frame();
  paint_editor_theme();
  static_cast<void>(
      engine::core::cvar_set_bool("editor.show_preferences", true));
  check_pages();
  ImGui::DestroyContext();
  engine::core::shutdown_cvars();
  engine::core::shutdown_logging();
  return g_tests.finish("editor_preferences_panel");
}
