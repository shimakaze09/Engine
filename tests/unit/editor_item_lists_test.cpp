// Verifies the lists whose items an author adds and removes in the
// Inspector, drawn headless with their own buttons: the plants of a Foliage
// Patch, each addition and removal one step of the history that leaves the
// other plants as they were; and the values an entity keeps for properties
// its script does not declare, listed under a note until one is removed,
// which one Undo brings back, an entity among them by its name.

#include "editor_project_fixture.h"
#include "editor_ui_fixture.h"

#include <cstdint>
#include <cstdio>
#include <string>

#include "../test_harness.h"
#include "editor_commands.h"
#include "editor_panels_inspector_custom.h"
#include "editor_script_properties.h"
#include "editor_session.h"
#include "engine/runtime/reflect_types.h"

namespace {

using namespace engine::editor;
namespace rt = engine::runtime;
using engine::tests::EditorUi;
using engine::tests::holds;
using engine::tests::write_file;

engine::tests::TestContext g_tests;

constexpr const char *kWindow = "List";
constexpr float kWidth = 420.0F;
constexpr float kHeight = 1200.0F;

void check(bool condition, const char *name) noexcept {
  g_tests.check(condition, name);
}

/// Draws `rows` in a window tall enough for them all.
template <typename Rows> void draw_window(Rows &&rows) {
  ImGui::SetNextWindowPos(ImVec2(0.0F, 0.0F));
  ImGui::SetNextWindowSize(ImVec2(kWidth, kHeight));
  ImGui::Begin(kWindow);
  rows();
  ImGui::End();
}

/// The id of what stands under `first` and `second`, each pushed in turn on
/// the window's own.
ImGuiID id_under(ImGuiID seed, const char *first, const char *second) noexcept {
  return ImHashStr(second, 0U, ImHashStr(first, 0U, seed));
}

/// Finds the button `id` near the window's right edge, where both a row's
/// button and a button across the panel reach, and presses it.
template <typename Draw>
bool press_button(EditorUi &ui, ImGuiID id, Draw &&draw) {
  const ImRect edge(kWidth - 48.0F, 0.0F, kWidth, kHeight);
  const ImVec2 at = ui.find(edge, id, draw);
  if (at.x < 0.0F) {
    return false;
  }
  static_cast<void>(ui.click(at, draw));
  return true;
}

/// A Foliage Patch's rows as the Inspector draws them: over a copy of the
/// component, applied when it reports a change.
struct PlantRows final {
  rt::World *world = nullptr;
  rt::Entity entity{};

  rt::FoliagePatchComponent stored() const noexcept {
    rt::FoliagePatchComponent patch{};
    static_cast<void>(world->get_foliage_patch_component(entity, &patch));
    return patch;
  }

  void operator()() {
    draw_window([this]() {
      rt::FoliagePatchComponent patch = stored();
      bool modified = false;
      draw_foliage_patch_fields(entity, patch, true, &modified);
      if (modified) {
        static_cast<void>(world->add_foliage_patch_component(entity, patch));
      }
    });
  }
};

/// The id of the button that removes plant `index`.
ImGuiID plant_button(std::uint32_t index) noexcept {
  const ImGuiWindow *const window = ImGui::FindWindowByName(kWindow);
  const int number = static_cast<int>(index);
  const ImGuiID seed = ImHashData(&number, sizeof(number), window->ID);
  char label[24] = {};
  std::snprintf(label, sizeof(label), "Plant %u",
                static_cast<unsigned>(index) + 1U);
  return id_under(seed, label, "##remove");
}

void check_plants(EditorUi &ui, rt::World &world) {
  PlantRows rows{&world, world.create_scene_object()};
  check(world.add_foliage_patch_component(rows.entity,
                                          rt::FoliagePatchComponent{}),
        "an entity has a Foliage Patch");
  CommandHistory &history = editor_session().commandHistory;
  const std::uint32_t before = rows.stored().instanceCount;
  static_cast<void>(ui.frame(rows));
  ImGuiWindow *const window = ImGui::FindWindowByName(kWindow);
  window->StateStorage.SetBool(id_under(window->ID, "Plants", "##header"),
                               true);
  const ImGuiID add = window->GetID("Add Plant");
  check(press_button(ui, add, rows) && press_button(ui, add, rows) &&
            press_button(ui, add, rows),
        "Add Plant is there to press");
  check(rows.stored().instanceCount == (before + 3U),
        "each press adds a plant");
  history.undo();
  check(rows.stored().instanceCount == (before + 2U),
        "and is one step to undo");
  history.redo();

  rt::FoliagePatchComponent patch = rows.stored();
  for (std::uint32_t i = 0U; i < patch.instanceCount; ++i) {
    patch.instances[i].scale = 1.0F + static_cast<float>(i);
  }
  static_cast<void>(world.add_foliage_patch_component(rows.entity, patch));
  const std::string text = ui.frame(rows);
  check(holds(text, "Plant 3") && holds(text, "Offset") &&
            !holds(text, "Density"),
        "each plant has its rows, and none is for a value nothing reads");
  check(press_button(ui, plant_button(1U), rows),
        "a plant's heading has a button that removes it");
  const rt::FoliagePatchComponent left = rows.stored();
  check((left.instanceCount == (patch.instanceCount - 1U)) &&
            (left.instances[0].scale == 1.0F) &&
            (left.instances[1].scale == 3.0F),
        "it takes that plant alone, the next moving up");
  history.undo();
  const rt::FoliagePatchComponent back = rows.stored();
  check((back.instanceCount == patch.instanceCount) &&
            (back.instances[1].scale == 2.0F) &&
            (back.instances[2].scale == 3.0F),
        "one Undo puts it back in its place");
  history.clear();
}

void check_kept_values(EditorUi &ui, rt::World &world) {
  check(write_file("assets/door.lua",
                   "local M = {}\nM.properties = { speed = 1.0 }\n"
                   "return M\n"),
        "a script declares one property");
  const rt::Entity entity = world.create_scene_object();
  rt::ScriptComponent script{};
  rt::ScriptPropertiesComponent values{};
  rt::ScriptPropertyValue three{};
  three.type = rt::ScriptPropertyType::Float;
  three.floatValue = 3.5F;
  rt::ScriptPropertyValue gate{};
  gate.type = rt::ScriptPropertyType::Entity;
  gate.entity = world.persistent_id(world.create_scene_object());
  rt::NameComponent name{};
  std::snprintf(name.name, sizeof(name.name), "North Gate");
  check(rt::script_behaviour_append(&script, "assets/door.lua") &&
            world.add_script_component(entity, script) &&
            rt::script_properties_set(&values, 0U, "speed", three) &&
            rt::script_properties_set(&values, 0U, "old_speed", three) &&
            rt::script_properties_set(&values, 0U, "old_gate", gate) &&
            world.add_name_component(
                world.find_entity_by_persistent_id(gate.entity), name) &&
            world.add_script_properties(entity, values),
        "an entity has a value for it and two for properties it lost");
  const auto draw = [entity]() {
    draw_window([entity]() {
      draw_script_property_fields(entity, 0U, "assets/door.lua");
    });
  };
  const std::string text = ui.frame(draw);
  const std::size_t note = text.find("properties its script does not declare");
  check((note != std::string::npos) &&
            (text.find("old_speed", note) != std::string::npos) &&
            (text.find("3.5", note) != std::string::npos),
        "a value the script does not declare is listed under a note");
  check((note != std::string::npos) &&
            (text.find("North Gate", note) != std::string::npos),
        "one that names an entity shows its name");

  ImGuiWindow *const window = ImGui::FindWindowByName(kWindow);
  const ImGuiID list = window->GetID("ScriptProperties");
  check(press_button(ui, id_under(list, "old_speed", "##remove"), draw),
        "each has a button that removes it");
  const rt::ScriptPropertiesComponent *stored =
      world.get_script_properties_ptr(entity);
  check((stored != nullptr) && (stored->count == 2U) &&
            (rt::script_property_override(*stored, 0U, "speed") != nullptr) &&
            (rt::script_property_override(*stored, 0U, "old_gate") != nullptr),
        "which takes that value and no other");
  check(press_button(ui, id_under(list, "old_gate", "##remove"), draw) &&
            !holds(ui.frame(draw), "does not declare"),
        "with none left, the note goes too");
  editor_session().commandHistory.undo();
  stored = world.get_script_properties_ptr(entity);
  check((stored != nullptr) && (stored->count == 2U),
        "one Undo brings one back");
  inspector_abandon_pending_edit();
  editor_session().commandHistory.clear();
  reset_script_property_schemas();
}

} // namespace

int main() {
  engine::tests::ScratchProject project("engine_item_lists_test_wd");
  EditorUi ui(900.0F, 1300.0F);
  if (!project.ready() || !ui.ready()) {
    return 2;
  }
  rt::ensure_runtime_reflection_registered();
  check_plants(ui, project.world());
  check_kept_values(ui, project.world());
  return g_tests.finish("editor_item_lists");
}
