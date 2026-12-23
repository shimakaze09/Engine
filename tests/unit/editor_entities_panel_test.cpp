// Verifies the Entities panel's rows, drawn headless through the panel: an
// entity with no name, or an empty one, has one label in the panel, the
// pickers and the camera notice, never a blank (#948); a name shows whole,
// also one with "##" in it, and one longer than its row on hover; a row deep
// in the tree keeps the room for its name; the search, the + and the scene's
// name stay while the rows scroll; an entity selected elsewhere is brought
// into view with its parents opened, once, so the author may scroll away or
// close them again; renaming one under a closed parent opens it, one the
// search hides is listed for as long, and a click inside the field keeps the
// rename; a right-click on the scene's row opens the creation menu; the mark
// of unsaved changes says how to save them; a row dropped on another becomes
// its child, and dropped under the rows a root again, and the one dragged
// keeps its name at the pointer once it is scrolled out of sight; and an
// entity closed in the tree is still closed after it moves under another.

#include "editor_ui_fixture.h"

#include <array>
#include <cstddef>
#include <cstdio>
#include <memory>
#include <new>
#include <string>

#include "../test_harness.h"
#include "editor_commands.h"
#include "editor_entity_rename.h"
#include "editor_entity_symbol.h"
#include "editor_panels_entities.h"
#include "editor_reference_pickers.h"
#include "editor_scene_document.h"
#include "editor_scene_query.h"
#include "editor_session.h"
#include "editor_shortcuts.h"
#include "engine/editor/editor.h"
#include "engine/runtime/world.h"

namespace {

using namespace engine::editor;
using engine::runtime::CameraComponent;
using engine::runtime::Entity;
using engine::runtime::kInvalidEntity;
using engine::runtime::NameComponent;
using engine::runtime::PersistentId;
using engine::runtime::Transform;
using engine::runtime::World;
using engine::tests::child_window;
using engine::tests::EditorUi;
using engine::tests::holds;

engine::tests::TestContext g_tests;

constexpr float kPanelWidth = 260.0F;
constexpr float kPanelHeight = 420.0F;
constexpr const char *kRows = "##entities_rows";

/// Across the rows: where even a deep one reaches, and on the chevron of a
/// row at the root.
constexpr float kRowX = 200.0F;
constexpr float kRootChevronX = 27.0F;

void check(bool condition, const char *name) noexcept {
  g_tests.check(condition, name);
}

void draw_panel() noexcept {
  ImGui::SetNextWindowPos(ImVec2(0.0F, 0.0F));
  ImGui::SetNextWindowSize(ImVec2(kPanelWidth, kPanelHeight));
  draw_entities_panel();
}

Entity add_named(World &world, const char *name) noexcept {
  const Entity entity = world.create_scene_object();
  NameComponent component{};
  std::snprintf(component.name, sizeof(component.name), "%s", name);
  static_cast<void>(world.add_name_component(entity, component));
  return entity;
}

std::string name_of(const World &world, Entity entity) noexcept {
  NameComponent name{};
  return world.get_name_component(entity, &name) ? std::string(name.name)
                                                 : std::string();
}

PersistentId parent_of(const World &world, Entity entity) noexcept {
  Transform transform{};
  static_cast<void>(world.get_transform(entity, &transform));
  return transform.parentId;
}

void place_under(World &world, Entity child, Entity parent) noexcept {
  Transform transform{};
  static_cast<void>(world.get_transform(child, &transform));
  transform.parentId = world.persistent_id(parent);
  static_cast<void>(world.add_transform(child, transform));
}

/// The height at which `entity`'s row lies under the pointer; below zero
/// while no part of the panel shows it.
float row_height_of(EditorUi &ui, Entity entity) {
  const ImGuiWindow *const rows = child_window(kEntitiesWindow, kRows);
  if (rows == nullptr) {
    return -1.0F;
  }
  char id[32] = {};
  std::snprintf(id, sizeof(id), "###entity_%u", entity.index);
  const ImGuiID target = ImHashStr(id, 0U, rows->ID);
  for (float y = 0.0F; y < kPanelHeight; y += 5.0F) {
    static_cast<void>(ui.point(ImVec2(kRowX, y), draw_panel));
    if (GImGui->HoveredId == target) {
      return y + 2.0F;
    }
  }
  return -1.0F;
}

/// Turns the wheel by `notches` over the rows, up for a positive count, and
/// draws until the scrolling has settled; returns how far they then are.
float turn_wheel(EditorUi &ui, float notches) {
  static_cast<void>(ui.point(ImVec2(kRowX, kPanelHeight * 0.5F), draw_panel));
  ImGui::GetIO().AddMouseWheelEvent(0.0F, notches);
  for (int i = 0; i < 4; ++i) {
    static_cast<void>(ui.frame(draw_panel));
  }
  return child_window(kEntitiesWindow, kRows)->Scroll.y;
}

std::size_t count_of(const std::string &text, const std::string &part) {
  std::size_t count = 0U;
  for (std::size_t at = text.find(part); at != std::string::npos;
       at = text.find(part, at + part.size())) {
    ++count;
  }
  return count;
}

void check_label_of_unnamed(EditorUi &ui, World &world) {
  const Entity nameless = world.create_scene_object();
  const Entity empty = add_named(world, "");
  char ofNameless[kEntityLabelSize] = {};
  char ofEmpty[kEntityLabelSize] = {};
  entity_display_label(world, nameless, ofNameless, sizeof(ofNameless));
  entity_display_label(world, empty, ofEmpty, sizeof(ofEmpty));
  char expected[32] = {};
  std::snprintf(expected, sizeof(expected), "Entity [%u]", empty.index);
  check(std::string(ofEmpty) == expected,
        "an entity with an empty name is called by its index");

  static_cast<void>(ui.frame(draw_panel));
  const std::string panel = ui.frame(draw_panel);
  check(holds(panel, ofNameless) && holds(panel, ofEmpty),
        "the panel shows both of them by that label");

  EntityPickerResult hits[4];
  check((filter_entities_by_name(world, "entity [", hits, 4U) == 1U) &&
            (std::string(hits[0].name) == ofEmpty),
        "a picker lists the empty-named one, found by the label");
  PersistentId target = world.persistent_id(empty);
  const std::string picker = ui.frame([&target]() {
    ImGui::Begin("Pickers");
    static_cast<void>(draw_entity_reference_picker("Target", &target));
    ImGui::End();
  });
  check(holds(picker, ofEmpty), "a field that names it shows the label");

  CameraComponent camera{};
  camera.active = true;
  static_cast<void>(world.add_camera_component(nameless, camera));
  static_cast<void>(world.add_camera_component(empty, camera));
  char notice[256] = {};
  check(game_camera_notice(world, notice, sizeof(notice)) &&
            holds(notice, "Camera \"Entity ["),
        "so does the notice about two cameras that tie");
  static_cast<void>(world.destroy_entity(nameless));
  static_cast<void>(world.destroy_entity(empty));
}

void check_long_name(EditorUi &ui, World &world) {
  const std::string longName =
      "Lighthouse Lamp Room Upper Gallery Railing Section Northwest";
  const Entity cut = add_named(world, longName.c_str());
  const Entity whole = add_named(world, "Crate");
  static_cast<void>(ui.frame(draw_panel));
  const std::string onCut =
      ui.rest(ImVec2(kRowX, row_height_of(ui, cut)), draw_panel);
  check(count_of(onCut, longName) == 2U,
        "hovering a name cut by its row shows it whole");
  const std::string onWhole =
      ui.rest(ImVec2(kRowX, row_height_of(ui, whole)), draw_panel);
  check(count_of(onWhole, "Crate") == 1U,
        "a name that fits its row needs no tooltip");
  static_cast<void>(world.destroy_entity(cut));
  static_cast<void>(world.destroy_entity(whole));
}

/// In an ImGui label "##" ends what is shown.
void check_name_with_hashes(EditorUi &ui, World &world) {
  const Entity door = add_named(world, "Door##north");
  static_cast<void>(ui.frame(draw_panel));
  check(holds(ui.frame(draw_panel), "Door##north"),
        "a name with ## in it shows whole");
  static_cast<void>(world.destroy_entity(door));
}

/// Where across the panel `entity`'s row starts: the first pixel at which it
/// lies under the pointer; below zero while no part of the panel shows it.
float row_start_of(EditorUi &ui, Entity entity) {
  const float y = row_height_of(ui, entity);
  const ImGuiID target = GImGui->HoveredId;
  for (float x = 0.0F; (y >= 0.0F) && (x < kPanelWidth); x += 1.0F) {
    static_cast<void>(ui.point(ImVec2(x, y), draw_panel));
    if (GImGui->HoveredId == target) {
      return x;
    }
  }
  return -1.0F;
}

/// Entities one under another: more levels than the panel is wide enough to
/// set apart, and few enough for all their rows to show at once.
void check_deep_rows(EditorUi &ui, World &world) {
  std::array<Entity, 10U> levels{};
  for (std::size_t i = 0U; i < levels.size(); ++i) {
    levels[i] = add_named(world, "Floor");
    if (i > 0U) {
      place_under(world, levels[i], levels[i - 1U]);
    }
  }
  static_cast<void>(ui.frame(draw_panel));
  static_cast<void>(ui.frame(draw_panel));
  const float step = ImGui::GetStyle().IndentSpacing;
  const float root = row_start_of(ui, levels[0]);
  check((row_start_of(ui, levels[1]) == (root + step)) &&
            (row_start_of(ui, levels[2]) == (root + (step * 2.0F))),
        "a child's row starts one step further in than its parent's");
  const ImGuiWindow *const rows = child_window(kEntitiesWindow, kRows);
  const float deepest = row_start_of(ui, levels.back());
  check((deepest > (root + (step * 2.0F))) &&
            ((rows->WorkRect.Max.x - deepest) >= 100.0F),
        "the deepest row still has the room for its symbol and its name");
  check(deepest == row_start_of(ui, levels[levels.size() - 2U]),
        "since the levels past the panel's room start at one edge");
  check(rows->ScrollMax.x == 0.0F, "so none reaches past the panel");
  for (const Entity entity : levels) {
    static_cast<void>(world.destroy_entity(entity));
  }
}

/// Enough rows to scroll, then one with a child, out of sight at the end.
struct LongScene final {
  Entity parent = kInvalidEntity;
  Entity child = kInvalidEntity;
};

LongScene fill_scene(World &world) noexcept {
  for (int i = 0; i < 40; ++i) {
    char name[16] = {};
    std::snprintf(name, sizeof(name), "Rock %d", i);
    static_cast<void>(add_named(world, name));
  }
  LongScene scene{};
  scene.parent = add_named(world, "Harbor");
  scene.child = add_named(world, "Crane");
  place_under(world, scene.child, scene.parent);
  return scene;
}

void check_toolbar_stays(EditorUi &ui) {
  static_cast<void>(turn_wheel(ui, 100.0F));
  ImGuiWindow *const panel = ImGui::FindWindowByName(kEntitiesWindow);
  const ImGuiID button = panel->GetID("##entities_create");
  const ImVec2 create(panel->WorkRect.Max.x - 8.0F,
                      panel->WorkRect.Min.y + 10.0F);
  static_cast<void>(ui.point(create, draw_panel));
  static_cast<void>(ui.frame(draw_panel));
  check(GImGui->HoveredId == button, "the + ends the panel's first row");
  check(turn_wheel(ui, -100.0F) > 0.0F, "the rows scroll");
  check(panel->ScrollMax.y == 0.0F, "the panel itself does not");
  static_cast<void>(ui.point(create, draw_panel));
  const std::string scrolled = ui.frame(draw_panel);
  check((GImGui->HoveredId == button) &&
            holds(scrolled, scene_document_display_name()),
        "the + and the scene's name stay where they were");
}

void check_selection_is_revealed(EditorUi &ui, const LongScene &scene) {
  static_cast<void>(turn_wheel(ui, 100.0F));
  check(row_height_of(ui, scene.parent) < 0.0F,
        "the scene's last rows are out of sight");
  select_entity(scene.parent, false);
  static_cast<void>(ui.frame(draw_panel));
  static_cast<void>(ui.frame(draw_panel));
  const float parentY = row_height_of(ui, scene.parent);
  check(parentY >= 0.0F, "an entity selected elsewhere is scrolled to");
  check(row_height_of(ui, scene.child) >= 0.0F, "its child shows under it");
  select_entity(scene.child, false);
  static_cast<void>(ui.click(
      ImVec2(kRootChevronX, row_height_of(ui, scene.parent)), draw_panel));
  check((row_height_of(ui, scene.child) < 0.0F) &&
            (selected_entity() == scene.child),
        "a click on the chevron closes the row and selects nothing");
  select_entity(scene.parent, false);
  static_cast<void>(ui.frame(draw_panel));

  static_cast<void>(turn_wheel(ui, 100.0F));
  select_entity(scene.child, false);
  static_cast<void>(ui.frame(draw_panel));
  static_cast<void>(ui.frame(draw_panel));
  check(row_height_of(ui, scene.child) >= 0.0F,
        "one under a closed parent has it opened");
  check(turn_wheel(ui, 100.0F) == 0.0F,
        "scrolling away from the selection is not undone");
}

void check_closed_stays_closed(EditorUi &ui, const LongScene &scene) {
  select_entity(scene.parent, false);
  static_cast<void>(ui.frame(draw_panel));
  select_entity(scene.child, false);
  static_cast<void>(ui.frame(draw_panel));
  static_cast<void>(ui.frame(draw_panel));
  const ImVec2 chevron(kRootChevronX, row_height_of(ui, scene.parent));
  static_cast<void>(ui.click(chevron, draw_panel));
  static_cast<void>(ui.frame(draw_panel));
  check((selected_entity() == scene.child) &&
            (row_height_of(ui, scene.child) < 0.0F),
        "closing the selection's parent keeps it closed");
}

/// Runs with the child selected and its parent closed.
void check_rename_in_view(EditorUi &ui, World &world, const LongScene &scene) {
  check(run_editor_action(EditorAction::Rename), "Rename starts");
  for (int i = 0; i < 3; ++i) {
    static_cast<void>(ui.frame(draw_panel));
  }
  check(ImGui::GetIO().WantTextInput,
        "renaming an entity under a closed parent opens it, field ready");
  // The field has the keyboard, so it is where ImGui's own focus is.
  ImGuiWindow *const rows = child_window(kEntitiesWindow, kRows);
  const ImRect field = ImGui::WindowRectRelToAbs(rows, rows->NavRectRel[0]);
  static_cast<void>(ui.click(field.GetCenter(), draw_panel));
  static_cast<void>(ui.frame(draw_panel));
  check(entity_rename_active_for(scene.child) && ImGui::GetIO().WantTextInput,
        "a click inside the field keeps the rename");
  static_cast<void>(ui.press(ImGuiKey_A, draw_panel, ImGuiMod_Ctrl));
  static_cast<void>(ui.type("Winch", draw_panel));
  static_cast<void>(ui.press(ImGuiKey_Enter, draw_panel));
  check(name_of(world, scene.child) == "Winch", "Enter gives the typed name");
}

/// Runs with nothing searched for and nothing renamed.
void check_rename_past_the_search(EditorUi &ui, const LongScene &scene) {
  char *const search = editor_session().entities.filter;
  std::snprintf(search, sizeof(editor_session().entities.filter), "rock 1");
  select_entity(scene.parent, false);
  static_cast<void>(ui.frame(draw_panel));
  check(row_height_of(ui, scene.parent) < 0.0F,
        "a search lists only what matches it");
  check(run_editor_action(EditorAction::Rename), "Rename starts there too");
  for (int i = 0; i < 3; ++i) {
    static_cast<void>(ui.frame(draw_panel));
  }
  check(entity_rename_active_for(scene.parent) && ImGui::GetIO().WantTextInput,
        "one the search hides is listed while it is renamed, field ready");
  static_cast<void>(ui.press(ImGuiKey_Escape, draw_panel));
  static_cast<void>(ui.frame(draw_panel));
  check(!entity_rename_active_for(scene.parent) &&
            (row_height_of(ui, scene.parent) < 0.0F),
        "and no longer than that");
  search[0] = '\0';
  static_cast<void>(ui.frame(draw_panel));
}

void check_scene_row(EditorUi &ui) {
  // Right above the rows, half a row and the gap between them up.
  const ImVec2 sceneRow(kRowX,
                        child_window(kEntitiesWindow, kRows)->Pos.y - 17.0F);
  const Entity made = execute_entity_create(EntitySpawnPlacement{});
  check((made != kInvalidEntity) && scene_document_is_dirty(),
        "a creation leaves the scene to save");
  const std::string onScene = ui.rest(sceneRow, draw_panel);
  check(holds(onScene, "(edited)") &&
            holds(onScene, "Unsaved changes. Save the scene"),
        "the scene's row marks it and says how to save");
  static_cast<void>(ui.click(sceneRow, draw_panel, ImGuiMouseButton_Right));
  const std::string menu = ui.frame(draw_panel);
  check(holds(menu, "Create Empty") && holds(menu, "3D Object"),
        "a right-click on the scene's row offers what can be created");
  ImGui::ClosePopupsExceptModals();
  static_cast<void>(editor_session().commandHistory.undo());
  static_cast<void>(ui.frame(draw_panel));
}

/// Presses at `from`, carries what is there to `to` and lets go.
void drag(EditorUi &ui, ImVec2 from, ImVec2 to) {
  ImGuiIO &io = ImGui::GetIO();
  static_cast<void>(ui.point(from, draw_panel));
  io.AddMouseButtonEvent(ImGuiMouseButton_Left, true);
  static_cast<void>(ui.frame(draw_panel));
  for (int i = 1; i <= 4; ++i) {
    const float share = static_cast<float>(i) / 4.0F;
    static_cast<void>(ui.point(ImVec2(from.x + ((to.x - from.x) * share),
                                      from.y + ((to.y - from.y) * share)),
                               draw_panel));
  }
  io.AddMouseButtonEvent(ImGuiMouseButton_Left, false);
  static_cast<void>(ui.frame(draw_panel));
  static_cast<void>(ui.frame(draw_panel));
}

void check_drops(EditorUi &ui, World &world) {
  const Entity shelf = add_named(world, "Shelf");
  const Entity book = add_named(world, "Book");
  static_cast<void>(ui.frame(draw_panel));
  const ImVec2 onShelf(kRowX, row_height_of(ui, shelf));
  drag(ui, ImVec2(kRowX, row_height_of(ui, book)), onShelf);
  check(parent_of(world, book) == world.persistent_id(shelf),
        "a row dropped on another becomes its child");
  drag(ui, ImVec2(kRowX, row_height_of(ui, book)),
       ImVec2(kRowX, kPanelHeight - 30.0F));
  check(parent_of(world, book) == engine::runtime::kInvalidPersistentId,
        "dropped under the rows it is a root again");
}

/// Runs with more rows than the panel shows.
void check_dragged_out_of_sight(EditorUi &ui, World &world) {
  static_cast<void>(turn_wheel(ui, 100.0F));
  const Entity rock = world.find_entity_by_name("Rock 0");
  const PersistentId parent = parent_of(world, rock);
  ImGuiIO &io = ImGui::GetIO();
  static_cast<void>(
      ui.point(ImVec2(kRowX, row_height_of(ui, rock)), draw_panel));
  io.AddMouseButtonEvent(ImGuiMouseButton_Left, true);
  static_cast<void>(ui.frame(draw_panel));
  static_cast<void>(ui.point(ImVec2(kRowX, kPanelHeight * 0.5F), draw_panel));
  check(turn_wheel(ui, -20.0F) > 0.0F, "the rows scroll during a drag");
  const std::string text = ui.frame(draw_panel);
  check(ImGui::IsDragDropActive() && (count_of(text, "Rock 0") == 1U) &&
            !holds(text, "..."),
        "the one dragged is still named at the pointer, its row out of sight");
  // Let go outside the panel, over nothing that takes it.
  static_cast<void>(
      ui.point(ImVec2(kPanelWidth * 2.0F, kPanelHeight), draw_panel));
  io.AddMouseButtonEvent(ImGuiMouseButton_Left, false);
  static_cast<void>(ui.frame(draw_panel));
  static_cast<void>(ui.frame(draw_panel));
  check(!ImGui::IsDragDropActive() && (parent_of(world, rock) == parent),
        "and let go over nothing it stays where it was");
}

/// Runs on what check_drops left: a Shelf and a Book, both roots.
void check_open_state_moves_along(EditorUi &ui, World &world) {
  const Entity shelf = world.find_entity_by_name("Shelf");
  const Entity book = world.find_entity_by_name("Book");
  const Entity page = add_named(world, "Page");
  place_under(world, page, book);
  check(row_height_of(ui, page) >= 0.0F, "a child has a row of its own");
  static_cast<void>(
      ui.click(ImVec2(kRootChevronX, row_height_of(ui, book)), draw_panel));
  check(row_height_of(ui, page) < 0.0F, "until its parent is closed");
  place_under(world, book, shelf);
  static_cast<void>(ui.frame(draw_panel));
  check((row_height_of(ui, book) >= 0.0F) && (row_height_of(ui, page) < 0.0F),
        "a closed entity is still closed under another parent");
}

} // namespace

int main() {
  EditorUi ui(640.0F, 480.0F);
  std::unique_ptr<World> world(new (std::nothrow) World());
  if (!ui.ready() || (world == nullptr)) {
    return 2;
  }
  editor_set_world(world.get());
  check_label_of_unnamed(ui, *world);
  check_long_name(ui, *world);
  check_name_with_hashes(ui, *world);
  check_deep_rows(ui, *world);
  check_drops(ui, *world);
  check_open_state_moves_along(ui, *world);
  const LongScene scene = fill_scene(*world);
  static_cast<void>(ui.frame(draw_panel));
  check_toolbar_stays(ui);
  check_selection_is_revealed(ui, scene);
  check_closed_stays_closed(ui, scene);
  check_rename_in_view(ui, *world, scene);
  check_rename_past_the_search(ui, scene);
  check_dragged_out_of_sight(ui, *world);
  check_scene_row(ui);
  editor_session().commandHistory.clear();
  editor_set_world(nullptr);
  return g_tests.finish("editor_entities_panel");
}
