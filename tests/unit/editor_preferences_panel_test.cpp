// Verifies the Preferences window (editor/src/editor_preferences.h) on
// headless ImGui frames: it opens on its Appearance page, its pages are
// listed down its left side and a click on one shows that page, and a
// click on the Light theme's card makes Light the theme; the Keyboard page's
// search leaves the actions that match, and keys pressed for one are taken,
// or refused under its row when another action has them, but not the letters
// typed into the search while one waits for its keys; and no two rows of a
// page answer to one id.

#include "editor_ui_fixture.h"

#include <cstdio>
#include <cstring>
#include <string>

#include "../test_harness.h"
#include "editor_preferences.h"
#include "editor_shortcuts.h"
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
  g_tests.check((before.find("Restore Defaults") == std::string::npos) &&
                    (after.find("Restore Defaults") != std::string::npos),
                "a click on Keyboard shows the Keyboard page");
}

/// The page the window shows now has no two controls under one id.
void check_ids(const char *name) {
  const ImGuiWindow *const window = ImGui::FindWindowByName("Preferences");
  const std::string shared = engine::tests::find_shared_ids(
      window->Rect(), []() { static_cast<void>(frame()); });
  if (!shared.empty()) {
    std::fprintf(stderr, "%s:%s\n", name, shared.c_str());
  }
  g_tests.check(shared.empty(), name);
}

/// Where the button that holds `label`'s shortcut is on the Keyboard page.
ImVec2 find_shortcut(const char *label) noexcept {
  ImGuiWindow *const page = child_window("##preferences_page_");
  const ImGuiID target =
      ImHashStr("###shortcut", 0U, ImHashStr(label, 0U, page->ID));
  for (float y = page->Pos.y; y < page->Pos.y + page->Size.y; y += 6.0F) {
    for (float x = page->Pos.x + (page->Size.x * 0.4F);
         x < page->Pos.x + page->Size.x; x += 40.0F) {
      ImGui::GetIO().AddMousePosEvent(x, y);
      static_cast<void>(frame());
      if (GImGui->HoveredId == target) {
        return ImVec2(x, y);
      }
    }
  }
  return ImVec2(-1.0F, -1.0F);
}

/// Presses and releases `key` with Ctrl, and returns the frame after.
std::string press_ctrl(ImGuiKey key) {
  ImGuiIO &io = ImGui::GetIO();
  io.AddKeyEvent(ImGuiMod_Ctrl, true);
  io.AddKeyEvent(key, true);
  static_cast<void>(frame());
  io.AddKeyEvent(key, false);
  io.AddKeyEvent(ImGuiMod_Ctrl, false);
  static_cast<void>(frame());
  return frame();
}

/// The Keyboard page, on which check_pages leaves the window.
void check_keyboard() {
  const char *const save = editor_shortcut(EditorAction::SaveScene).label;
  const char *const undo = editor_shortcut(EditorAction::Undo).label;
  click(find_in("##preferences_page_", "##shortcut_search"));
  ImGui::GetIO().AddInputCharactersUTF8(save);
  static_cast<void>(frame());
  const std::string found = frame();
  g_tests.check((found.find(save) != std::string::npos) &&
                    (found.find(undo) == std::string::npos),
                "the search leaves the actions that match it");
  const std::string before = editor_shortcut_text(EditorAction::SaveScene);
  const ImVec2 at = find_shortcut(save);
  click(at);
  g_tests.check(frame().find("Press the new keys") != std::string::npos,
                "a click on a shortcut waits for its new keys");
  // Ctrl+Z, which Undo has.
  const std::string refused = press_ctrl(ImGuiKey_Z);
  const std::string why = std::string(undo) + " already uses that shortcut.";
  g_tests.check((refused.find(why) != std::string::npos) &&
                    (before == editor_shortcut_text(EditorAction::SaveScene)),
                "keys another action has are refused under the row, naming it");
  click(at);
  const std::string taken = press_ctrl(ImGuiKey_J);
  g_tests.check((taken.find("already uses") == std::string::npos) &&
                    (std::string(editor_shortcut_text(
                         EditorAction::SaveScene)) == "Ctrl+J"),
                "free ones are taken, and the refusal goes");
  click(at);
  const bool waiting = shortcut_capture_target() == EditorAction::SaveScene;
  click(find_in("##preferences_page_", "##shortcut_search"));
  ImGuiIO &io = ImGui::GetIO();
  io.AddKeyEvent(ImGuiKey_K, true);
  io.AddInputCharacter('k');
  static_cast<void>(frame());
  io.AddKeyEvent(ImGuiKey_K, false);
  static_cast<void>(frame());
  g_tests.check(waiting && (shortcut_capture_target() == EditorAction::Count) &&
                    (std::string(editor_shortcut_text(
                         EditorAction::SaveScene)) == "Ctrl+J"),
                "a letter typed into the search is none for the one waiting");
  reset_editor_shortcuts();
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
  // Ctrl is Ctrl on every platform: on a Mac, ImGui swaps it with Cmd as
  // the event comes in.
  io.ConfigMacOSXBehaviors = false;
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
  check_ids("no two rows of the Keyboard page answer to one id");
  check_keyboard();
  for (const char *page : {"Scene", "Appearance"}) {
    click(find_in("##preferences_pages_",
                  (std::string("###page_") + page).c_str()));
    check_ids((std::string("nor do two of the ") + page + " page").c_str());
  }
  ImGui::DestroyContext();
  engine::core::shutdown_cvars();
  engine::core::shutdown_logging();
  return g_tests.finish("editor_preferences_panel");
}
