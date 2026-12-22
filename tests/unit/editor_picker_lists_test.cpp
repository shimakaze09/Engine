// Verifies the list a reference field opens (editor_reference_pickers.h),
// drawn headless: its search has the keyboard and is empty each time, so
// typing narrows it at once; Enter takes the first match, or the row the
// arrow keys moved to; Escape closes it
// and changes nothing; None empties the field; it says when nothing answers
// the search and when there is nothing to choose; and a field whose entity
// is gone says which, over a button that empties it, its row still saying
// what it is for.

#include "editor_project_fixture.h"
#include "editor_ui_fixture.h"

#include <cstdio>
#include <string>

#include "../test_harness.h"
#include "editor_facet_properties.h"
#include "editor_menu_keys.h"
#include "editor_reference_pickers.h"
#include "editor_session.h"

namespace {

using namespace engine::editor;
using engine::runtime::Entity;
using engine::runtime::kInvalidPersistentId;
using engine::runtime::PersistentId;
using engine::runtime::World;
using engine::tests::EditorUi;
using engine::tests::find_menu_row;
using engine::tests::holds;
using engine::tests::item_middle;
using engine::tests::top_popup;
using engine::tests::write_file;

engine::tests::TestContext g_tests;

void check(bool condition, const char *name) noexcept {
  g_tests.check(condition, name);
}

/// A window at the corner with one entity field, where its value is, and how
/// far down its label.
struct EntityField final {
  PersistentId value = kInvalidPersistentId;
  EntityPickerFilter filter{};
  ImVec2 at{};
  float labelY = 0.0F;

  void operator()() {
    ImGui::SetNextWindowPos(ImVec2(0.0F, 0.0F));
    ImGui::SetNextWindowSize(ImVec2(420.0F, 200.0F));
    ImGui::Begin("Field");
    labelY = ImGui::GetCursorScreenPos().y + (ImGui::GetFrameHeight() * 0.5F);
    static_cast<void>(draw_entity_reference_picker("Target", &value, filter));
    at = item_middle();
    explain_row("What it follows.");
    ImGui::End();
    // As the editor does each frame: the keys move through an open list.
    update_menu_keys();
  }
};

/// The same with a script's path.
struct PathField final {
  char value[128] = {};
  ImVec2 at{};

  void operator()() {
    ImGui::SetNextWindowPos(ImVec2(0.0F, 0.0F));
    ImGui::SetNextWindowSize(ImVec2(420.0F, 200.0F));
    ImGui::Begin("Field");
    static_cast<void>(
        draw_path_reference_picker("Script", value, sizeof(value), ".lua"));
    at = item_middle();
    ImGui::End();
  }
};

/// Opens the field's list with a click and returns what it then shows.
template <typename Field> std::string open_list(EditorUi &ui, Field &field) {
  static_cast<void>(ui.frame(field));
  static_cast<void>(ui.click(field.at, field));
  static_cast<void>(ui.frame(field));
  return ui.frame(field);
}

PersistentId add_named(World &world, const char *name) noexcept {
  const Entity entity = world.create_scene_object();
  engine::runtime::NameComponent component{};
  std::snprintf(component.name, sizeof(component.name), "%s", name);
  static_cast<void>(world.add_name_component(entity, component));
  return world.persistent_id(entity);
}

void check_search(EditorUi &ui, EntityField &field, PersistentId beacon) {
  const std::string open = open_list(ui, field);
  check(holds(open, "Beacon") && holds(open, "Crane"),
        "a click on the field lists what can be chosen");
  check(ImGui::GetIO().WantTextInput, "its search has the keyboard at once");
  static_cast<void>(ui.type("bea", field));
  const std::string narrowed = ui.frame(field);
  check(holds(narrowed, "Beacon") && !holds(narrowed, "Crane"),
        "typing narrows the list, in any case");
  static_cast<void>(ui.press(ImGuiKey_Enter, field));
  check((field.value == beacon) && (top_popup() == nullptr),
        "Enter takes the first match and closes the list");
}

/// Two entities answer "cr": Crane, the older, stands first.
void check_arrow_keys(EditorUi &ui, EntityField &field, PersistentId crate) {
  static_cast<void>(open_list(ui, field));
  static_cast<void>(ui.type("cr", field));
  static_cast<void>(ui.frame(field));
  static_cast<void>(ui.press(ImGuiKey_DownArrow, field));
  static_cast<void>(ui.press(ImGuiKey_DownArrow, field));
  static_cast<void>(ui.press(ImGuiKey_DownArrow, field));
  static_cast<void>(ui.press(ImGuiKey_Enter, field));
  static_cast<void>(ui.frame(field));
  check(field.value == crate,
        "Enter on a row the arrow keys reached takes that one, not the "
        "first match");
  static_cast<void>(open_list(ui, field));
  static_cast<void>(ui.type("cr", field));
  static_cast<void>(ui.frame(field));
  static_cast<void>(ui.press(ImGuiKey_DownArrow, field));
  static_cast<void>(ui.press(ImGuiKey_Enter, field));
  static_cast<void>(ui.frame(field));
  check((field.value == kInvalidPersistentId) && (top_popup() == nullptr),
        "and on None, over the matches, empties the field");
}

void check_escape(EditorUi &ui, EntityField &field) {
  const PersistentId before = field.value;
  const std::string open = open_list(ui, field);
  check(holds(open, "Crane"), "opened again, the search starts empty");
  static_cast<void>(ui.type("cra", field));
  static_cast<void>(ui.press(ImGuiKey_Escape, field));
  check((top_popup() == nullptr) && (field.value == before),
        "one Escape closes the list and changes nothing");
}

void check_no_match(EditorUi &ui, EntityField &field) {
  const PersistentId before = field.value;
  static_cast<void>(open_list(ui, field));
  static_cast<void>(ui.type("nothing like it", field));
  check(holds(ui.frame(field), "No matches"),
        "a search nothing answers says so");
  static_cast<void>(ui.press(ImGuiKey_Enter, field));
  check((field.value == before) && (top_popup() != nullptr),
        "and Enter then chooses nothing");
  static_cast<void>(ui.press(ImGuiKey_Escape, field));
}

void check_none(EditorUi &ui, EntityField &field) {
  check(field.value != kInvalidPersistentId, "the field names an entity");
  static_cast<void>(open_list(ui, field));
  static_cast<void>(ui.click(find_menu_row(ui, "None", field), field));
  check(field.value == kInvalidPersistentId, "None empties the field");
  check(holds(ui.frame(field), "None"), "which then reads None");
}

bool refuse_all(const World &, Entity, const void *) noexcept { return false; }

void check_nothing_to_choose(EditorUi &ui) {
  EntityField field{};
  field.filter.test = &refuse_all;
  const std::string open = open_list(ui, field);
  check(holds(open, "No entity to choose yet") && !holds(open, "No matches"),
        "a list with nothing to offer says that, not that a search failed");
  static_cast<void>(ui.press(ImGuiKey_Escape, field));
}

void check_missing(EditorUi &ui, World &world) {
  EntityField field{};
  field.value = add_named(world, "Lantern");
  const PersistentId gone = field.value;
  static_cast<void>(
      world.destroy_entity(world.find_entity_by_persistent_id(gone)));
  const std::string text = ui.frame(field);
  char which[48] = {};
  std::snprintf(which, sizeof(which), "Missing entity (id %u)",
                static_cast<unsigned>(gone));
  check(holds(text, "Missing") && holds(text, which),
        "a field whose entity is gone says which it was");
  check(holds(ui.rest(ImVec2(30.0F, field.labelY), field), "What it follows."),
        "and its label still says what it is for");
  const ImGuiWindow *const window = ImGui::FindWindowByName("Field");
  const ImGuiID clear =
      ImHashStr("Clear", 0U, ImHashStr("Target", 0U, window->ID));
  static_cast<void>(ui.click(ui.find(window->Rect(), clear, field), field));
  check(field.value == kInvalidPersistentId, "its Clear button empties it");
}

void check_paths(EditorUi &ui) {
  check(write_file("assets/scripts/door.lua", "return {}\n") &&
            write_file("assets/scripts/deep/lamp.lua", "return {}\n") &&
            write_file("assets/scripts/notes.txt", "a note\n"),
        "a project has two scripts and a note");
  PathField field{};
  const std::string open = open_list(ui, field);
  check(holds(open, "door.lua") && holds(open, "deep/lamp.lua") &&
            !holds(open, "notes.txt"),
        "a path field lists the files it takes, in every folder");
  static_cast<void>(ui.type("LAMP", field));
  static_cast<void>(ui.frame(field));
  static_cast<void>(ui.press(ImGuiKey_Enter, field));
  check(std::string(field.value) == "assets/scripts/deep/lamp.lua",
        "and takes the first match whole");
}

} // namespace

int main() {
  engine::tests::ScratchProject project("engine_picker_lists_test_wd");
  EditorUi ui(900.0F, 700.0F);
  if (!project.ready() || !ui.ready()) {
    return 2;
  }
  World &world = project.world();
  EntityField field{};
  field.value = add_named(world, "Anchor");
  const PersistentId beacon = add_named(world, "Beacon");
  static_cast<void>(add_named(world, "Crane"));
  const PersistentId crate = add_named(world, "Crate");
  check_search(ui, field, beacon);
  check_arrow_keys(ui, field, crate);
  field.value = beacon;
  check_escape(ui, field);
  check_no_match(ui, field);
  check_none(ui, field);
  check_nothing_to_choose(ui);
  check_missing(ui, world);
  check_paths(ui);
  return g_tests.finish("editor_picker_lists");
}
