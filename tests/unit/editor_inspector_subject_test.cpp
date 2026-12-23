// Verifies that what is typed in the Inspector goes to what it was typed
// for (#1640: a click on another entity gave the typed number to that one).
// The Entities panel and the Inspector are drawn headless in the editor's
// order, the tree first, so that a press on a row changes the selection
// before the Inspector's field is drawn. However the selection changes
// meanwhile, by a click, a right-click, Ctrl+click or an agent's command,
// the value lands on the entity, the entities or the asset it was typed
// for, as one undo step, and what is selected next keeps its own; a value
// typed for an entity deleted meanwhile goes nowhere; a list the Inspector
// had open closes; and the Inspector then shows the new selection, of which
// a component that every entity in it has is one section.

#include "editor_project_fixture.h"
#include "editor_ui_fixture.h"

#include <cstdio>
#include <string>

#include "../test_harness.h"
#include "editor_asset_index.h"
#include "editor_import_settings.h"
#include "editor_menu_keys.h"
#include "editor_panels_entities.h"
#include "editor_panels_inspector.h"
#include "editor_session.h"
#include "engine/runtime/world.h"

namespace {

using namespace engine::editor;
using engine::runtime::Entity;
using engine::runtime::NameComponent;
using engine::runtime::Transform;
using engine::runtime::World;
using engine::tests::child_window;
using engine::tests::EditorUi;
using engine::tests::holds;
using engine::tests::inspector_item;
using engine::tests::inspector_number;
using engine::tests::write_asset;

engine::tests::TestContext g_tests;

constexpr float kTreeWidth = 260.0F;
constexpr float kInspectorWidth = 420.0F;
constexpr float kHeight = 700.0F;
constexpr ImVec2 kNowhere(-100.0F, -100.0F);

constexpr const char *kFirstModel = "assets/hero.gltf";
constexpr const char *kSecondModel = "assets/shed.gltf";

void check(bool condition, const char *name) noexcept {
  g_tests.check(condition, name);
}

/// Reports `condition` as `what` after the way the selection changed.
void check_way(bool condition, const char *way, const char *what) noexcept {
  char name[160] = {};
  std::snprintf(name, sizeof(name), "%s: %s", way, what);
  g_tests.check(condition, name);
}

/// Both panels side by side, in the order the editor draws them, and the
/// keys of an open menu, which Escape closes.
void draw_panels() noexcept {
  ImGui::SetNextWindowPos(ImVec2(0.0F, 0.0F));
  ImGui::SetNextWindowSize(ImVec2(kTreeWidth, kHeight));
  draw_entities_panel();
  ImGui::SetNextWindowPos(ImVec2(kTreeWidth, 0.0F));
  ImGui::SetNextWindowSize(ImVec2(kInspectorWidth, kHeight));
  draw_inspector_panel();
  update_menu_keys();
}

/// The id of the height, the Y of the Position, in the Inspector.
ImGuiID height_field() noexcept {
  return inspector_number("Transform", "position", 1);
}

/// Clicks the Inspector's item `id`; false when it has none.
bool press(EditorUi &ui, ImGuiID id) {
  const ImRect panel(kTreeWidth, 0.0F, kTreeWidth + kInspectorWidth, kHeight);
  const ImVec2 at = ui.find(panel, id, draw_panels);
  if (at.x < 0.0F) {
    return false;
  }
  static_cast<void>(ui.click(at, draw_panels));
  return true;
}

/// Types `text` over the value of the Inspector's field `id` and leaves it
/// at that, the keyboard still in the field; false when the field did not
/// take it.
bool type_over(EditorUi &ui, ImGuiID id, const char *text) {
  if (!press(ui, id)) {
    return false;
  }
  static_cast<void>(ui.press(ImGuiKey_A, draw_panels, ImGuiMod_Ctrl));
  static_cast<void>(ui.type(text, draw_panels));
  return ImGui::GetActiveID() == id;
}

/// Where the tree has the row of `entity`, on its name; a failure when it has
/// none.
ImVec2 row_of(EditorUi &ui, Entity entity) {
  static_cast<void>(ui.frame(draw_panels));
  const ImGuiWindow *const rows =
      child_window(kEntitiesWindow, "##entities_rows");
  char id[32] = {};
  std::snprintf(id, sizeof(id), "###entity_%u", entity.index);
  const ImVec2 at = ui.find(ImRect(100.0F, 0.0F, 110.0F, kHeight),
                            ImHashStr(id, 0U, rows->ID), draw_panels);
  check(at.x > 0.0F, "the tree has a row for the entity");
  return at;
}

/// Draws until what the last input began is done, the pointer off both
/// panels, and returns the last frame's text.
std::string settle(EditorUi &ui) {
  static_cast<void>(ui.point(kNowhere, draw_panels));
  static_cast<void>(ui.frame(draw_panels));
  return ui.frame(draw_panels);
}

float height_of(const World &world, Entity entity) noexcept {
  Transform transform{};
  return world.get_transform(entity, &transform) ? transform.position.y : -1.0F;
}

std::string name_of(const World &world, Entity entity) noexcept {
  NameComponent name{};
  return world.get_name_component(entity, &name) ? std::string(name.name)
                                                 : std::string();
}

/// Adds an entity named `name` at height 1.
Entity add_entity(World &world, const char *name) noexcept {
  const Entity entity = world.create_scene_object();
  Transform transform{};
  transform.position.y = 1.0F;
  static_cast<void>(world.add_transform(entity, transform));
  NameComponent component{};
  std::snprintf(component.name, sizeof(component.name), "%s", name);
  static_cast<void>(world.add_name_component(entity, component));
  return entity;
}

/// Two entities for one check, the first selected, and no edit to undo; the
/// second alone has a collider, whose section says which one is shown.
class Stage final {
public:
  explicit Stage(World &world) noexcept
      : first(add_entity(world, "Crate")), second(add_entity(world, "Lamp")),
        m_world(world) {
    static_cast<void>(world.add_collider(second, engine::runtime::Collider{}));
    select_entity(first, false);
    editor_session().commandHistory.clear();
  }
  Stage(const Stage &) = delete;
  Stage &operator=(const Stage &) = delete;
  ~Stage() {
    clear_entity_selection();
    editor_session().commandHistory.clear();
    for (const Entity entity : {first, second}) {
      if (m_world.is_alive(entity)) {
        static_cast<void>(m_world.destroy_entity(entity));
      }
    }
  }

  Entity first;
  Entity second;

private:
  World &m_world;
};

/// One way the selection moves from the first entity to the second, whose
/// row is at `row`.
struct Way final {
  const char *name;
  void (*select)(EditorUi &ui, ImVec2 row, Entity second);
  /// Whether the first stays selected with it.
  bool together;
};

void click_row(EditorUi &ui, ImVec2 row, Entity) {
  static_cast<void>(ui.click(row, draw_panels));
}

void right_click_row(EditorUi &ui, ImVec2 row, Entity) {
  static_cast<void>(ui.click(row, draw_panels, ImGuiMouseButton_Right));
  static_cast<void>(ui.press(ImGuiKey_Escape, draw_panels));
}

void add_row(EditorUi &ui, ImVec2 row, Entity) {
  ImGui::GetIO().AddKeyEvent(ImGuiMod_Ctrl, true);
  static_cast<void>(ui.click(row, draw_panels));
  ImGui::GetIO().AddKeyEvent(ImGuiMod_Ctrl, false);
}

void select_by_command(EditorUi &, ImVec2, Entity second) {
  select_entity(second, false);
}

constexpr Way kWays[] = {
    {"a click on another row", &click_row, false},
    {"a right-click on another row", &right_click_row, false},
    {"Ctrl+click on another row", &add_row, true},
    {"an agent's select", &select_by_command, false},
};

/// Whether the one edit there is, undone, leaves none and gives `entity`
/// its height of 1 back.
bool is_one_step(const World &world, Entity entity) noexcept {
  CommandHistory &history = editor_session().commandHistory;
  return history.can_undo() && history.undo() && !history.can_undo() &&
         (height_of(world, entity) == 1.0F);
}

void check_number(EditorUi &ui, World &world, const Way &way) {
  const Stage stage(world);
  const ImVec2 row = row_of(ui, stage.second);
  check_way(type_over(ui, height_field(), "77") &&
                (height_of(world, stage.first) == 1.0F),
            way.name, "a height is being typed for the first entity");
  way.select(ui, row, stage.second);
  const std::string text = settle(ui);
  check_way(height_of(world, stage.first) == 77.0F, way.name,
            "the height goes to the entity it was typed for");
  check_way(height_of(world, stage.second) == 1.0F, way.name,
            "the entity selected next keeps its own");
  check_way(is_entity_selected(stage.second) &&
                (is_entity_selected(stage.first) == way.together),
            way.name, "the selection is what was asked for");
  check_way(way.together ? holds(text, "2 entities selected")
                         : holds(text, "Half Extents"),
            way.name, "the Inspector shows it");
  check_way(is_one_step(world, stage.first), way.name,
            "the height is one undo step");
}

void check_name(EditorUi &ui, World &world, const Way &way) {
  const Stage stage(world);
  const ImVec2 row = row_of(ui, stage.second);
  check_way(type_over(ui, inspector_item({"##Name"}), "Barrel"), way.name,
            "a name is being typed for the first entity");
  way.select(ui, row, stage.second);
  static_cast<void>(settle(ui));
  check_way((name_of(world, stage.first) == "Barrel") &&
                (name_of(world, stage.second) == "Lamp"),
            way.name, "the name goes to the entity it was typed for alone");
}

void check_several(EditorUi &ui, World &world) {
  const Stage stage(world);
  const Entity third = add_entity(world, "Barrel");
  const ImVec2 row = row_of(ui, third);
  select_entity(stage.second, true);
  static_cast<void>(settle(ui));
  check(type_over(ui, height_field(), "5"),
        "a height is being typed for two entities");
  static_cast<void>(ui.click(row, draw_panels));
  static_cast<void>(settle(ui));
  check((height_of(world, stage.first) == 5.0F) &&
            (height_of(world, stage.second) == 5.0F),
        "a height typed for several entities goes to each of them");
  check((height_of(world, third) == 1.0F) && is_entity_selected(third) &&
            (editor_session().selectedEntityCount == 1U),
        "and not to the one clicked meanwhile, which is selected");
  check(is_one_step(world, stage.first) &&
            (height_of(world, stage.second) == 1.0F),
        "as one undo step");
  static_cast<void>(world.destroy_entity(third));
}

/// An entity made right after the first is deleted takes its place in the
/// World, under a new generation.
void check_deleted(EditorUi &ui, World &world) {
  const Stage stage(world);
  static_cast<void>(ui.frame(draw_panels));
  check(type_over(ui, height_field(), "77"),
        "a height is being typed for an entity about to be deleted");
  static_cast<void>(world.destroy_entity(stage.first));
  const Entity next = add_entity(world, "Barrel");
  select_entity(next, false);
  static_cast<void>(settle(ui));
  check((height_of(world, next) == 1.0F) &&
            (height_of(world, stage.second) == 1.0F) &&
            !editor_session().commandHistory.can_undo(),
        "a height typed for an entity that is gone goes nowhere");
  check(type_over(ui, height_field(), "3"), "the next one's is typed over");
  static_cast<void>(ui.press(ImGuiKey_Enter, draw_panels));
  check(height_of(world, next) == 3.0F, "and takes what is typed for it");
  static_cast<void>(world.destroy_entity(next));
}

void check_open_list(EditorUi &ui, World &world) {
  const Stage stage(world);
  static_cast<void>(
      world.add_collider(stage.first, engine::runtime::Collider{}));
  static_cast<void>(settle(ui));
  check(press(ui, inspector_item({"Collider", "Shape", "##value"})) &&
            !GImGui->OpenPopupStack.empty(),
        "the Collider's list of shapes opens");
  select_entity(stage.second, false);
  static_cast<void>(settle(ui));
  check(GImGui->OpenPopupStack.empty() && is_entity_selected(stage.second),
        "and closes when another entity is selected");
  check(!editor_session().commandHistory.can_undo(), "with no edit made");
}

/// Two cameras are edited together; a Camera once had no section for that
/// (#225). What only one of the two has is not shown.
void check_shared_component(EditorUi &ui, World &world) {
  const Stage stage(world);
  const engine::runtime::CameraComponent camera{};
  check(world.add_camera_component(stage.first, camera) &&
            world.add_camera_component(stage.second, camera),
        "both entities are cameras");
  select_entity(stage.second, true);
  const std::string text = settle(ui);
  check(holds(text, "2 entities selected") && holds(text, "Field of View"),
        "two cameras share a section of the Camera's fields");
  check(!holds(text, "Half Extents"),
        "the collider that one of them has is not among the sections");
}

/// A field of another panel is none of the Inspector's: it keeps the
/// keyboard while the selection changes.
void check_other_panels_field(EditorUi &ui, World &world) {
  const Stage stage(world);
  static_cast<void>(settle(ui));
  const ImGuiWindow *const tree = ImGui::FindWindowByName(kEntitiesWindow);
  const ImVec2 search =
      ui.find(tree->Rect(),
              ImGui::GetIDWithSeed("##entities_search", nullptr, tree->ID),
              draw_panels);
  static_cast<void>(ui.click(search, draw_panels));
  static_cast<void>(ui.type("Cra", draw_panels));
  const ImGuiID typing = ImGui::GetActiveID();
  select_entity(stage.second, false);
  static_cast<void>(ui.frame(draw_panels));
  static_cast<void>(ui.frame(draw_panels));
  check((typing != 0U) && (ImGui::GetActiveID() == typing),
        "the tree's search keeps the keyboard while an agent selects");
  static_cast<void>(ui.press(ImGuiKey_Escape, draw_panels));
}

/// The factor the import settings of the model at `path` scale it by.
float scale_of(const char *path) noexcept {
  const ImportSettingsDocument *const doc = import_settings_for_asset(path);
  return (doc != nullptr) ? doc->resolved.mesh.scaleFactor : -1.0F;
}

void check_asset(EditorUi &ui) {
  char first[kMaxAssetIndexPath] = {};
  char second[kMaxAssetIndexPath] = {};
  check(asset_listed_path(kFirstModel, first, sizeof(first)) &&
            asset_listed_path(kSecondModel, second, sizeof(second)),
        "both models are listed");
  select_asset(first);
  static_cast<void>(settle(ui));
  check(type_over(ui, inspector_item({"Scale Factor", "##value"}), "3"),
        "a scale is being typed for a model");
  select_asset(second);
  static_cast<void>(settle(ui));
  check(scale_of(first) == 3.0F, "the scale goes to the model it is for");
  check((scale_of(second) == 1.0F) &&
            (std::string(editor_session().selectedAssetPath) == second),
        "and not to the one selected meanwhile");
  select_asset("");
}

} // namespace

int main() {
  engine::tests::ScratchProject project("engine_inspector_subject_test_wd");
  if (!project.ready() || !write_asset(kFirstModel, '1') ||
      !write_asset(kSecondModel, '2') || !rebuild_asset_index()) {
    return 2;
  }
  {
    EditorUi ui(kTreeWidth + kInspectorWidth, kHeight);
    // As the editor has it: a click on a number types into it.
    ImGui::GetIO().ConfigDragClickToInputText = true;
    static_cast<void>(settle(ui));
    for (const Way &way : kWays) {
      check_number(ui, project.world(), way);
      check_name(ui, project.world(), way);
    }
    check_several(ui, project.world());
    check_deleted(ui, project.world());
    check_open_list(ui, project.world());
    check_shared_component(ui, project.world());
    check_other_panels_field(ui, project.world());
    check_asset(ui);
  }
  asset_index_reset();
  return g_tests.finish("editor_inspector_subject");
}
