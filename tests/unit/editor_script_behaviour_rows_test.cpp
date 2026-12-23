// Verifies how the Script section lays out an entity's behaviours
// (editor_script_behaviours.h), drawn headless over a project with scripts
// in it: one behaviour reads as its Source and an Enabled switch under no
// heading; two are each headed by their script's name, and Move Up on the
// second one's menu puts it first as one undoable step; Add Behaviour is
// offered under the list, and the scripts it lists stay inside the window
// wherever the button is, with no None among them, which would add nothing;
// and a right-click on a property the script declares, on its label as on
// its value, opens the menu that resets it, which its tooltip promises only
// while the scene can be edited.

#include "editor_project_fixture.h"
#include "editor_ui_fixture.h"

#include <cstdio>
#include <cstring>
#include <string>

#include "../test_harness.h"
#include "editor_menu_keys.h"
#include "editor_panels_inspector.h"
#include "editor_script_behaviours.h"
#include "editor_script_properties.h"
#include "editor_session.h"
#include "engine/runtime/world.h"

namespace {

using engine::editor::editor_session;
using engine::editor::PlayState;
using engine::runtime::Entity;
using engine::runtime::ScriptComponent;
using engine::runtime::ScriptPropertiesComponent;
using engine::runtime::World;
using engine::tests::EditorUi;
using engine::tests::find_menu_row;
using engine::tests::holds;
using engine::tests::inspector_item;
using engine::tests::top_popup;
using engine::tests::write_file;

engine::tests::TestContext g_tests;

constexpr const char *kWindow = "Behaviours";
constexpr const char *kDoor = "assets/scripts/door.lua";
constexpr float kWidth = 420.0F;

void check(bool condition, const char *name) noexcept {
  g_tests.check(condition, name);
}

/// `entity`'s behaviour list in a window of its own, `top` pixels down.
struct List final {
  World &world;
  Entity entity;
  float top = 0.0F;

  void operator()() const {
    ScriptComponent script{};
    const ScriptComponent *stored = world.get_script_component_ptr(entity);
    if (stored != nullptr) {
      script = *stored;
    }
    ImGui::SetNextWindowPos(ImVec2(0.0F, top));
    ImGui::SetNextWindowSize(ImVec2(kWidth, 400.0F));
    ImGui::Begin(kWindow);
    static_cast<void>(
        engine::editor::draw_script_behaviour_list(entity, script));
    ImGui::End();
    // As the editor does each frame: Escape closes an open menu.
    engine::editor::update_menu_keys();
  }
};

/// The id behaviour `b`'s menu button takes in the list's window.
ImGuiID menu_button_id(int b) noexcept {
  ImGuiID id = ImGui::GetIDWithSeed(b, ImGui::FindWindowByName(kWindow)->ID);
  for (const char *part : {"###behaviour_heading", "##behaviour_menu"}) {
    id = ImGui::GetIDWithSeed(part, nullptr, id);
  }
  return id;
}

const char *first_script(World &world, Entity entity) {
  const ScriptComponent *stored = world.get_script_component_ptr(entity);
  return (stored != nullptr) ? stored->behaviours[0].scriptPath : "";
}

void check_rows(EditorUi &ui, World &world) {
  const Entity entity = world.create_scene_object();
  const List list{world, entity};
  ScriptComponent script{};
  check(engine::runtime::script_behaviour_append(&script, "alpha.lua") &&
            world.add_script_component(entity, script),
        "an entity with one behaviour");
  const std::string one = ui.frame(list);
  check(holds(one, "Source") && holds(one, "Enabled") &&
            holds(one, "Add Behaviour") && !holds(one, "Alpha"),
        "one behaviour reads as its Source and Enabled, unheaded, "
        "with Add Behaviour under it");

  check(engine::runtime::script_behaviour_append(&script, "beta.lua") &&
            world.add_script_component(entity, script),
        "the entity runs a second behaviour");
  const std::string two = ui.frame(list);
  check(holds(two, "Alpha") && holds(two, "Beta"),
        "two behaviours are each headed by their script's name");

  auto &history = editor_session().commandHistory;
  history.clear();
  const ImVec2 menu = ui.find(ImGui::FindWindowByName(kWindow)->Rect(),
                              menu_button_id(1), list, ImVec2(8.0F, 4.0F));
  check(menu.x >= 0.0F, "the second behaviour has a menu button");
  static_cast<void>(ui.click(menu, list));
  static_cast<void>(ui.frame(list));
  const ImVec2 moveUp = find_menu_row(ui, "Move Up", list);
  check(moveUp.x >= 0.0F, "its menu offers Move Up");
  static_cast<void>(ui.click(moveUp, list));
  check(std::strcmp(first_script(world, entity), "beta.lua") == 0,
        "Move Up puts the second behaviour first");
  check(history.undo() &&
            (std::strcmp(first_script(world, entity), "alpha.lua") == 0),
        "and one undo puts it back");
  history.clear();
  static_cast<void>(world.destroy_entity(entity));
}

/// Thirty scripts, more than the window has room for under the button or
/// over it.
bool write_scripts() {
  bool written = write_file(kDoor, "local M = {}\n"
                                   "M.properties = { speed = 1.0 }\n"
                                   "return M\n");
  for (int i = 0; i < 29; ++i) {
    char path[64] = {};
    std::snprintf(path, sizeof(path), "assets/scripts/npc_%02d.lua", i);
    written = written && write_file(path, "return {}\n");
  }
  return written;
}

void check_script_list(EditorUi &ui, World &world) {
  const Entity entity = world.create_scene_object();
  const ImVec2 window = ImGui::GetIO().DisplaySize;
  for (const float top : {0.0F, window.y - 60.0F}) {
    const List list{world, entity, top};
    static_cast<void>(ui.frame(list));
    const ImGuiWindow *const behaviours = ImGui::FindWindowByName(kWindow);
    const ImVec2 button = ui.find(
        behaviours->Rect(),
        ImGui::GetIDWithSeed("Add Behaviour", nullptr, behaviours->ID), list);
    static_cast<void>(ui.click(button, list));
    static_cast<void>(ui.frame(list));
    const std::string text = ui.frame(list);
    check(holds(text, "door.lua") && !holds(text, "None"),
          "Add Behaviour lists the project's scripts, and no None");
    const ImRect menu =
        (top_popup() != nullptr) ? top_popup()->Rect() : ImRect();
    check((menu.GetHeight() > 100.0F) && (menu.Min.y >= 0.0F) &&
              (menu.Max.y <= window.y) &&
              ((menu.Min.y >= button.y) || (menu.Max.y <= button.y)),
          "inside the window, beside its button and never over it");
    static_cast<void>(ui.press(ImGuiKey_Escape, list));
  }
  static_cast<void>(ui.press(ImGuiKey_Escape, List{world, entity}));
  static_cast<void>(world.destroy_entity(entity));
}

void draw_inspector() noexcept {
  ImGui::SetNextWindowPos(ImVec2(0.0F, 0.0F));
  ImGui::SetNextWindowSize(ImVec2(kWidth, ImGui::GetIO().DisplaySize.y));
  engine::editor::draw_inspector_panel();
  engine::editor::update_menu_keys();
}

/// The id of the value of the first behaviour's Speed in the Inspector.
ImGuiID speed_field() noexcept {
  ImGuiID id = ImGui::GetIDWithSeed(0, inspector_item({"Script"}));
  for (const char *part :
       {"ScriptProperties", "speed", "Speed", "##value", "##value"}) {
    id = ImGui::GetIDWithSeed(part, nullptr, id);
  }
  return id;
}

/// How many values of its own `entity` has for its scripts' properties.
std::size_t own_values(const World &world, Entity entity) noexcept {
  const ScriptPropertiesComponent *const own =
      world.get_script_properties_ptr(entity);
  return (own != nullptr) ? own->count : 0U;
}

void check_property_menu(EditorUi &ui, World &world) {
  const Entity entity = world.create_scene_object();
  ScriptComponent script{};
  ScriptPropertiesComponent own{};
  engine::runtime::ScriptPropertyValue fast{};
  fast.type = engine::runtime::ScriptPropertyType::Float;
  fast.floatValue = 3.0F;
  check(engine::runtime::script_behaviour_append(&script, kDoor) &&
            engine::runtime::script_properties_set(&own, 0U, "speed", fast) &&
            world.add_script_component(entity, script) &&
            world.add_script_properties(entity, own),
        "an entity's door is faster than its script says");
  engine::editor::select_entity(entity, false);
  editor_session().commandHistory.clear();
  static_cast<void>(ui.frame(draw_inspector));
  const ImVec2 value = ui.find(ImGui::FindWindowByName("Inspector")->Rect(),
                               speed_field(), draw_inspector);
  check(value.x > 0.0F, "the Inspector shows its speed");
  const ImVec2 label(40.0F, value.y);
  for (const ImVec2 at : {value, label}) {
    static_cast<void>(ui.click(at, draw_inspector, ImGuiMouseButton_Right));
    const std::string text = ui.frame(draw_inspector);
    check(holds(text, "Reset to Default") &&
              !holds(text, "Paste Component As New"),
          (at.x == label.x) ? "so does one on its label"
                            : "a right-click on the value offers its reset");
    static_cast<void>(ui.press(ImGuiKey_Escape, draw_inspector));
  }

  check(holds(ui.rest(label, draw_inspector), "right-click to reset it"),
        "its tooltip says how to reset it");
  editor_session().playState = PlayState::Playing;
  static_cast<void>(ui.frame(draw_inspector));
  // The banner over a playing entity moves its rows down.
  const ImVec2 moved = ui.find(ImGui::FindWindowByName("Inspector")->Rect(),
                               speed_field(), draw_inspector);
  const std::string playing = ui.rest(ImVec2(label.x, moved.y), draw_inspector);
  check(holds(playing, "This entity's value differs") &&
            !holds(playing, "right-click to reset it"),
        "but not while a run plays, when it cannot be");
  editor_session().playState = PlayState::Stopped;
  static_cast<void>(ui.frame(draw_inspector));

  static_cast<void>(ui.click(label, draw_inspector, ImGuiMouseButton_Right));
  static_cast<void>(ui.frame(draw_inspector));
  static_cast<void>(ui.click(
      find_menu_row(ui, "Reset to Default", draw_inspector), draw_inspector));
  static_cast<void>(ui.frame(draw_inspector));
  check(own_values(world, entity) == 0U,
        "the menu's row gives the script's value back");
  auto &history = editor_session().commandHistory;
  check(history.undo() && !history.can_undo() &&
            (own_values(world, entity) == 1U),
        "as one undoable step");
  history.clear();
  engine::editor::clear_entity_selection();
}

} // namespace

int main() {
  engine::tests::ScratchProject project("engine_behaviour_rows_test_wd");
  if (!project.ready() || !write_scripts()) {
    return 2;
  }
  {
    EditorUi ui(1280.0F, 720.0F);
    if (!ui.ready()) {
      return 96;
    }
    check_rows(ui, project.world());
    check_script_list(ui, project.world());
    check_property_menu(ui, project.world());
  }
  engine::editor::reset_script_property_schemas();
  return g_tests.finish("editor_script_behaviour_rows");
}
