// Verifies how the Script section lays out an entity's behaviours
// (editor_script_behaviours.h) on a headless ImGui frame: one behaviour
// reads as its Source and an Enabled switch under no heading; two are each
// headed by their script's name, and Move Up on the second one's menu puts
// it first as one undoable step; Add Behaviour is offered under the list.

#if defined(__clang__) && (defined(__x86_64__) || defined(__i386__)) &&        \
    !defined(__PRFCHWINTRIN_H)
#define __PRFCHWINTRIN_H // NOLINT(bugprone-reserved-identifier)
#endif

#include "imgui.h"
#include "imgui_internal.h"

#include <cstring>
#include <memory>
#include <new>
#include <string>

#include "../test_harness.h"
#include "editor_script_behaviours.h"
#include "editor_session.h"
#include "editor_theme.h"
#include "engine/core/cvar.h"
#include "engine/core/logging.h"
#include "engine/runtime/world.h"

namespace {

using engine::runtime::Entity;
using engine::runtime::ScriptComponent;
using engine::runtime::World;

engine::tests::TestContext g_tests;

constexpr const char *kWindow = "Behaviours";

/// One frame of `entity`'s behaviour list; its text, as ImGui's log reads
/// it.
std::string list_frame(World &world, Entity entity) {
  ScriptComponent script{};
  const ScriptComponent *stored = world.get_script_component_ptr(entity);
  if (stored != nullptr) {
    script = *stored;
  }
  ImGui::NewFrame();
  ImGui::SetNextWindowPos(ImVec2(0.0F, 0.0F));
  ImGui::SetNextWindowSize(ImVec2(420.0F, 400.0F));
  ImGui::Begin(kWindow);
  ImGui::LogToBuffer();
  static_cast<void>(engine::editor::draw_script_behaviour_list(entity, script));
  std::string text = GImGui->LogBuffer.c_str();
  ImGui::LogFinish();
  ImGui::End();
  ImGui::Render();
  return text;
}

/// The id behaviour `b`'s menu button takes in the list's window.
ImGuiID menu_button_id(int b) {
  ImGui::NewFrame();
  ImGui::Begin(kWindow);
  ImGui::PushID(b);
  // A "###" label hashes from its "###" on, whatever text comes before.
  ImGui::PushID("###behaviour_heading");
  const ImGuiID id = ImGui::GetID("##behaviour_menu");
  ImGui::PopID();
  ImGui::PopID();
  ImGui::End();
  ImGui::EndFrame();
  return id;
}

/// Where `target` is in `window`, found by hovering across it while the
/// list draws; (-1, -1) when no point hovers it.
ImVec2 find_item(World &world, Entity entity, ImGuiWindow *window,
                 ImGuiID target) {
  if (window == nullptr) {
    return ImVec2(-1.0F, -1.0F);
  }
  const ImVec2 min = window->Pos;
  const ImVec2 size = window->Size;
  for (float y = min.y; y < min.y + size.y; y += 4.0F) {
    for (float x = min.x; x < min.x + size.x; x += 8.0F) {
      ImGui::GetIO().AddMousePosEvent(x, y);
      static_cast<void>(list_frame(world, entity));
      if (GImGui->HoveredId == target) {
        return ImVec2(x, y);
      }
    }
  }
  return ImVec2(-1.0F, -1.0F);
}

void click(World &world, Entity entity, ImVec2 at) {
  ImGuiIO &io = ImGui::GetIO();
  io.AddMousePosEvent(at.x, at.y);
  static_cast<void>(list_frame(world, entity));
  io.AddMouseButtonEvent(ImGuiMouseButton_Left, true);
  static_cast<void>(list_frame(world, entity));
  io.AddMouseButtonEvent(ImGuiMouseButton_Left, false);
  static_cast<void>(list_frame(world, entity));
}

const char *first_script(World &world, Entity entity) {
  const ScriptComponent *stored = world.get_script_component_ptr(entity);
  return (stored != nullptr) ? stored->behaviours[0].scriptPath : "";
}

void check_rows(World &world) {
  const Entity entity = world.create_scene_object();
  ScriptComponent list{};
  g_tests.check(engine::runtime::script_behaviour_append(&list, "alpha.lua") &&
                    world.add_script_component(entity, list),
                "an entity with one behaviour");
  const std::string one = list_frame(world, entity);
  g_tests.check((one.find("Source") != std::string::npos) &&
                    (one.find("Enabled") != std::string::npos) &&
                    (one.find("Add Behaviour") != std::string::npos) &&
                    (one.find("Alpha") == std::string::npos),
                "one behaviour reads as its Source and Enabled, unheaded, "
                "with Add Behaviour under it");

  g_tests.check(engine::runtime::script_behaviour_append(&list, "beta.lua") &&
                    world.add_script_component(entity, list),
                "the entity runs a second behaviour");
  const std::string two = list_frame(world, entity);
  g_tests.check((two.find("Alpha") != std::string::npos) &&
                    (two.find("Beta") != std::string::npos),
                "two behaviours are each headed by their script's name");

  auto &history = engine::editor::editor_session().commandHistory;
  history.clear();
  const ImVec2 menu = find_item(world, entity, ImGui::FindWindowByName(kWindow),
                                menu_button_id(1));
  g_tests.check(menu.x >= 0.0F, "the second behaviour has a menu button");
  click(world, entity, menu);
  ImGuiWindow *popup = GImGui->OpenPopupStack.empty()
                           ? nullptr
                           : GImGui->OpenPopupStack.back().Window;
  const ImVec2 moveUp = find_item(
      world, entity, popup, (popup != nullptr) ? popup->GetID("Move Up") : 0U);
  g_tests.check(moveUp.x >= 0.0F, "its menu offers Move Up");
  click(world, entity, moveUp);
  g_tests.check(std::strcmp(first_script(world, entity), "beta.lua") == 0,
                "Move Up puts the second behaviour first");
  g_tests.check(history.undo() &&
                    (std::strcmp(first_script(world, entity), "alpha.lua") ==
                     0),
                "and one undo puts it back");
  history.clear();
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
  engine::editor::register_editor_theme();
  engine::editor::paint_editor_theme();

  std::unique_ptr<World> world(new (std::nothrow) World());
  if (world == nullptr) {
    return 2;
  }
  world->end_frame_phase();
  World *previous = engine::editor::editor_session().world;
  engine::editor::editor_session().world = world.get();
  check_rows(*world);
  engine::editor::editor_session().world = previous;

  ImGui::DestroyContext();
  engine::core::shutdown_cvars();
  engine::core::shutdown_logging();
  return g_tests.finish("editor_script_behaviour_rows");
}
