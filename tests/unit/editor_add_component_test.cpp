// Verifies the Inspector's Add Component menu (#750) through the production
// Inspector on headless ImGui frames, as Unity's Add Component works: the
// menu opens with the keyboard in its search; with no search the entries
// stand under their categories, and while searching they are one list, the
// better match first; Enter adds the top match as one undoable command and
// closes the menu, and with nothing typed adds nothing; Escape closes it
// adding nothing.

#if defined(__clang__) && (defined(__x86_64__) || defined(__i386__)) &&        \
    !defined(__PRFCHWINTRIN_H)
#define __PRFCHWINTRIN_H // NOLINT(bugprone-reserved-identifier)
#endif

#include "imgui.h"
#include "imgui_internal.h"

#include <memory>
#include <new>
#include <string>

#include "../test_harness.h"
#include "editor_panels_inspector.h"
#include "editor_session.h"
#include "editor_theme.h"
#include "engine/core/cvar.h"
#include "engine/core/logging.h"
#include "engine/editor/editor.h"
#include "engine/runtime/world.h"

namespace {

using namespace engine::editor;
using engine::runtime::Entity;
using engine::runtime::World;

engine::tests::TestContext g_tests;

/// One frame of the Inspector; its text and its menus', as ImGui's log
/// reads them.
std::string frame() noexcept {
  ImGui::NewFrame();
  ImGui::LogToBuffer();
  ImGui::SetNextWindowPos(ImVec2(0.0F, 0.0F));
  ImGui::SetNextWindowSize(ImVec2(420.0F, 700.0F));
  draw_inspector_panel();
  std::string text = GImGui->LogBuffer.c_str();
  ImGui::LogFinish();
  ImGui::Render();
  return text;
}

/// Where the Inspector's Add Component button is, found by hovering
/// across the Inspector; (-1, -1) when no point hovers it.
ImVec2 add_button() noexcept {
  ImGuiWindow *window = ImGui::FindWindowByName(kInspectorWindow);
  if (window == nullptr) {
    return ImVec2(-1.0F, -1.0F);
  }
  const ImGuiID target = window->GetID("Add Component");
  for (float y = window->Pos.y; y < window->Pos.y + window->Size.y;
       y += 6.0F) {
    ImGui::GetIO().AddMousePosEvent(window->Pos.x + (window->Size.x * 0.5F),
                                    y);
    static_cast<void>(frame());
    if (GImGui->HoveredId == target) {
      return ImVec2(window->Pos.x + (window->Size.x * 0.5F), y);
    }
  }
  return ImVec2(-1.0F, -1.0F);
}

/// Clicks the Add Component button and returns the frame after, the menu
/// open.
std::string open_menu() noexcept {
  const ImVec2 at = add_button();
  ImGuiIO &io = ImGui::GetIO();
  io.AddMousePosEvent(at.x, at.y);
  static_cast<void>(frame());
  io.AddMouseButtonEvent(ImGuiMouseButton_Left, true);
  static_cast<void>(frame());
  io.AddMouseButtonEvent(ImGuiMouseButton_Left, false);
  static_cast<void>(frame());
  io.AddMousePosEvent(-100.0F, -100.0F);
  static_cast<void>(frame());
  return frame();
}

/// Presses and releases `key` over two frames; the text of the frame
/// after.
std::string press(ImGuiKey key) noexcept {
  ImGuiIO &io = ImGui::GetIO();
  io.AddKeyEvent(key, true);
  static_cast<void>(frame());
  io.AddKeyEvent(key, false);
  static_cast<void>(frame());
  return frame();
}

bool menu_open() noexcept { return !GImGui->OpenPopupStack.empty(); }

bool has_light(const World &world, Entity entity) noexcept {
  engine::runtime::LightComponent light{};
  return world.get_light_component(entity, &light);
}

void check_menu(World &world) noexcept {
  const Entity entity = world.create_scene_object();
  select_entity(entity, false);
  auto &history = editor_session().commandHistory;
  history.clear();
  static_cast<void>(frame());
  const std::string grouped = open_menu();
  g_tests.check(menu_open() && (grouped.find("Rendering") != std::string::npos) &&
                    (grouped.find("Physics") != std::string::npos),
                "with no search the entries stand under their categories");
  g_tests.check(ImGui::GetIO().WantTextInput,
                "the menu opens with the keyboard in its search");
  static_cast<void>(press(ImGuiKey_Enter));
  g_tests.check(menu_open() && !history.can_undo(),
                "Enter with nothing typed adds nothing");
  static_cast<void>(press(ImGuiKey_Escape));
  static_cast<void>(open_menu());

  ImGui::GetIO().AddInputCharactersUTF8("light");
  static_cast<void>(frame());
  const std::string searched = frame();
  const std::size_t light = searched.find("Light");
  const std::size_t point = searched.find("Point Light");
  g_tests.check((searched.find("Rendering") == std::string::npos) &&
                    (searched.find("Collider") == std::string::npos) &&
                    (light != std::string::npos) &&
                    (point != std::string::npos) && (light < point),
                "a search is one list of the matches, the better match first");

  static_cast<void>(press(ImGuiKey_Enter));
  g_tests.check(has_light(world, entity) && !menu_open(),
                "Enter adds the top match and closes the menu");
  g_tests.check(history.undo() && !has_light(world, entity) &&
                    !history.can_undo(),
                "as one undoable command");

  static_cast<void>(open_menu());
  ImGui::GetIO().AddInputCharactersUTF8("light");
  static_cast<void>(frame());
  static_cast<void>(press(ImGuiKey_Escape));
  static_cast<void>(press(ImGuiKey_Escape));
  g_tests.check(!menu_open() && !has_light(world, entity) &&
                    !history.can_undo(),
                "Escape closes the menu and adds nothing");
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
  register_editor_theme();
  paint_editor_theme();

  std::unique_ptr<World> world(new (std::nothrow) World());
  if (world == nullptr) {
    return 2;
  }
  editor_set_world(world.get());
  check_menu(*world);
  editor_set_world(nullptr);

  ImGui::DestroyContext();
  engine::core::shutdown_cvars();
  engine::core::shutdown_logging();
  return g_tests.finish("editor_add_component");
}
