// Verifies the rows of the Inspector's sections, drawn headless through the
// panel itself: no two rows answer to one id, over an entity carrying
// every component, so an edit of one never moves another (#1631: a Fog's
// two Density rows did); a value a switch turns off keeps its row, right
// under the switch, greyed and saying which switch to turn, for one entity
// and for several, while a mode's own values show only in that mode; no
// component heads a category twice; a value that differs across several
// entities is dragged as far as the pointer goes, past the change that
// makes it one; while a run plays, Live Edit moves a sound's values and its
// Preview waits for Stop, saying so; a
// Mesh's color preset stands under its material and what lies past its
// textures under a heading; the header's Advanced button stays in a narrow
// panel however long the entity's kind; and an Inspector whose rows fit
// does not scroll.

#include "editor_ui_fixture.h"

#include <cstddef>
#include <cstdint>
#include <cstdio>
#include <memory>
#include <new>
#include <set>
#include <string>
#include <vector>

#include "../test_harness.h"
#include "editor_component_registry.h"
#include "editor_inspector_metadata.h"
#include "editor_live_edit.h"
#include "editor_panels_inspector.h"
#include "editor_panels_inspector_generic.h"
#include "editor_session.h"
#include "engine/editor/editor.h"
#include "engine/runtime/reflect_types.h"
#include "engine/runtime/world.h"

namespace {

using namespace engine::editor;
using engine::runtime::Entity;
using engine::runtime::FogComponent;
using engine::runtime::World;
using engine::tests::EditorUi;
using engine::tests::holds;
using engine::tests::inspector_item;
using engine::tests::inspector_number;
using engine::tests::item_middle;

engine::tests::TestContext g_tests;

constexpr const char *kFog = "engine::runtime::FogComponent";
constexpr float kPanelWidth = 420.0F;

void check(bool condition, const char *name) noexcept {
  g_tests.check(condition, name);
}

/// Draws the Inspector `height` tall at the window's corner.
void draw_inspector(float height) noexcept {
  ImGui::SetNextWindowPos(ImVec2(0.0F, 0.0F));
  ImGui::SetNextWindowSize(ImVec2(kPanelWidth, height));
  draw_inspector_panel();
}

const ImGuiWindow *inspector_window() noexcept {
  return ImGui::FindWindowByName("Inspector");
}

/// Adds every component to `entity`, each as the Add Component menu makes
/// it, and returns how many it took.
std::size_t add_every_component(Entity entity) noexcept {
  std::size_t added = 0U;
  for (std::size_t i = 0U; i < kComponentEditTypeCount; ++i) {
    const auto type = static_cast<ComponentEditType>(i);
    const ComponentEditSnapshot fresh{};
    if (has_component_of_type(type, entity) ||
        apply_component_snapshot(type, entity, true, fresh)) {
      ++added;
    }
  }
  return added;
}

void check_every_row_has_its_own_id(EditorUi &ui, World &world) {
  const Entity entity = world.create_scene_object();
  check(add_every_component(entity) == kComponentEditTypeCount,
        "one entity carries every component");
  select_entity(entity, false);
  const float height = ImGui::GetIO().DisplaySize.y;
  const auto draw = [height]() { draw_inspector(height); };
  static_cast<void>(ui.frame(draw));
  static_cast<void>(ui.frame(draw));
  const float hidden =
      (inspector_window() != nullptr) ? inspector_window()->ScrollMax.y : 1.0F;
  if (hidden > 0.0F) {
    std::fprintf(stderr, "%.0f pixels of the sections are out of sight\n",
                 static_cast<double>(hidden));
  }
  check(hidden == 0.0F, "the window is tall enough to show every section");
  const std::string shared = engine::tests::find_shared_ids(
      ImRect(0.0F, 0.0F, kPanelWidth, height),
      [&ui, &draw]() { static_cast<void>(ui.frame(draw)); });
  if (!shared.empty()) {
    std::fprintf(stderr, "rows under one id at%s\n", shared.c_str());
  }
  check(shared.empty(), "every row of every component has an id of its own");
}

/// One field of `fog` as a row in a window of its own, `at` its value.
struct FogRow final {
  FogComponent *fog = nullptr;
  const char *field = nullptr;
  ImVec2 at{};

  void operator()() {
    ImGui::SetNextWindowPos(ImVec2(0.0F, 0.0F));
    ImGui::SetNextWindowSize(ImVec2(kPanelWidth, 200.0F));
    ImGui::Begin("Row");
    static_cast<void>(draw_reflected_field(kFog, field, fog, nullptr, false));
    at = item_middle();
    ImGui::End();
  }
};

/// Drags the value of `row` a hand's breadth to the right.
void drag_row(EditorUi &ui, FogRow &row) {
  ImGuiIO &io = ImGui::GetIO();
  static_cast<void>(ui.frame(row));
  const ImVec2 at = row.at;
  static_cast<void>(ui.point(at, row));
  io.AddMouseButtonEvent(ImGuiMouseButton_Left, true);
  static_cast<void>(ui.frame(row));
  for (int i = 1; i <= 4; ++i) {
    static_cast<void>(
        ui.point(ImVec2(at.x + (static_cast<float>(i) * 25.0F), at.y), row));
  }
  io.AddMouseButtonEvent(ImGuiMouseButton_Left, false);
  static_cast<void>(ui.frame(row));
}

void check_switched_off_value(EditorUi &ui) {
  FogComponent fog{};
  fog.heightFog = false;
  FogRow row{&fog, "heightFalloff", {}};
  drag_row(ui, row);
  check(fog.heightFalloff == FogComponent{}.heightFalloff,
        "a value its switch turns off does not edit");
  static_cast<void>(ui.frame(row));
  const std::string why = ui.rest(row.at, row);
  check(holds(why, "How fast the height fog thins") &&
            holds(why, "To use it, turn on Height Fog."),
        "its tooltip says what it is for and which switch to turn");

  fog.heightFog = true;
  drag_row(ui, row);
  check(fog.heightFalloff > FogComponent{}.heightFalloff,
        "the switch turned on, the value edits");
  const std::string help = ui.rest(row.at, row);
  check(holds(help, "How fast the height fog thins") &&
            !holds(help, "To use it"),
        "and its tooltip only says what it is for");

  engine::runtime::PostVolumeComponent volume{};
  volume.global = true;
  const auto extents = [&volume]() {
    ImGui::SetNextWindowPos(ImVec2(0.0F, 0.0F));
    ImGui::SetNextWindowSize(ImVec2(kPanelWidth, 200.0F));
    ImGui::Begin("Volume");
    static_cast<void>(
        draw_reflected_field("engine::runtime::PostVolumeComponent",
                             "blendDistance", &volume, nullptr, false));
    ImGui::End();
  };
  static_cast<void>(ui.frame(extents));
  check(holds(ui.rest(ImVec2(30.0F, 45.0F), extents),
              "To use it, turn off Global."),
        "one a switch has to be off for says to turn it off");
}

/// The rows a component shows, as one text.
std::string rows_of(EditorUi &ui, const char *type, void *instance) {
  return ui.frame([type, instance]() {
    ImGui::SetNextWindowPos(ImVec2(0.0F, 0.0F));
    ImGui::SetNextWindowSize(ImVec2(kPanelWidth, 600.0F));
    ImGui::Begin("Rows");
    static_cast<void>(draw_reflected_component_fields(type, instance, false));
    ImGui::End();
  });
}

/// Whether `text` holds `first`, and past it `second`.
bool in_order(const std::string &text, const char *first,
              const char *second) noexcept {
  const std::size_t at = text.find(first);
  return (at != std::string::npos) &&
         (text.find(second, at) != std::string::npos);
}

void check_row_order(EditorUi &ui) {
  FogComponent fog{};
  fog.distanceMode = 1U;
  const std::string linear = rows_of(ui, kFog, &fog);
  check(holds(linear, "Start") && holds(linear, "End") &&
            (linear.find("Density") > linear.find("Height Fog")),
        "linear fog shows where it starts and ends, and no density");
  fog.distanceMode = 2U;
  const std::string exponential = rows_of(ui, kFog, &fog);
  check(!holds(exponential, "Start") &&
            (exponential.find("Density") < exponential.find("Height Fog")),
        "exponential fog shows its density instead");
  fog.distanceMode = 0U;
  const std::string off = rows_of(ui, kFog, &fog);
  check(!holds(off, "Start") && (off.find("Density") > off.find("Height Fog")),
        "no distance fog shows neither");
  check(in_order(off, "Height Fog", "Base Height") &&
            in_order(off, "Base Height", "Falloff"),
        "what a switch turns off stays under it");
  check(in_order(off, "Distance", "Distance Fog") &&
            in_order(off, "Color", "Height"),
        "the two kinds of fog stand under a heading each");

  // The registry lists Spatial after the two values it is for.
  engine::runtime::AudioSourceComponent sound{};
  const std::string heard =
      rows_of(ui, "engine::runtime::AudioSourceComponent", &sound);
  check(in_order(heard, "Spatial", "Min Distance") &&
            in_order(heard, "Spatial", "Rolloff"),
        "a value stands under its switch whatever order the type has them in");
  engine::runtime::SpringArmComponent arm{};
  const std::string held =
      rows_of(ui, "engine::runtime::SpringArmComponent", &arm);
  check(in_order(held, "Collision", "Collision Radius"),
        "and a spring arm's radius under its collision");
}

/// The Fog's section of two selected entities reads as one entity's does.
void check_multi_selection(EditorUi &ui, World &world) {
  const Entity first = world.create_scene_object();
  const Entity second = world.create_scene_object();
  FogComponent fog{};
  fog.distanceMode = 1U;
  check(world.add_fog(first, fog) && world.add_fog(second, fog),
        "two entities have fog");
  select_entity(first, false);
  select_entity(second, true);
  const std::string text = ui.frame([]() { draw_inspector(900.0F); });
  const std::size_t at = text.find("Fog");
  const std::string rows =
      (at != std::string::npos) ? text.substr(at) : std::string();
  check(holds(rows, "Start") && in_order(rows, "Color", "Height") &&
            in_order(rows, "Height Fog", "Base Height") &&
            (rows.find("Density") > rows.find("Height Fog")),
        "several entities' rows stand in one entity's order, under its "
        "headings");
}

/// A row ends its reading "(mixed)" with the first change of a drag, and
/// has to stay the row being dragged.
void check_mixed_drag(EditorUi &ui, World &world) {
  const Entity low = world.create_scene_object();
  const Entity high = world.create_scene_object();
  engine::runtime::Transform transform{};
  transform.position.y = 50.0F;
  static_cast<void>(world.add_transform(high, transform));
  select_entity(low, false);
  select_entity(high, true);
  const auto draw = []() { draw_inspector(900.0F); };
  static_cast<void>(ui.frame(draw));
  check(holds(ui.frame(draw), "Position (mixed)"),
        "two entities at different heights read as mixed");
  const ImVec2 at = ui.find(inspector_window()->Rect(),
                            inspector_number("Transform", "position", 1), draw);
  const auto height_of = [&world](Entity entity) {
    engine::runtime::Transform now{};
    static_cast<void>(world.get_transform(entity, &now));
    return now.position.y;
  };
  ImGuiIO &io = ImGui::GetIO();
  static_cast<void>(ui.point(at, draw));
  io.AddMouseButtonEvent(ImGuiMouseButton_Left, true);
  static_cast<void>(ui.frame(draw));
  static_cast<void>(ui.point(ImVec2(at.x + 20.0F, at.y), draw));
  const float first = height_of(low);
  static_cast<void>(ui.point(ImVec2(at.x + 80.0F, at.y), draw));
  static_cast<void>(ui.point(ImVec2(at.x + 140.0F, at.y), draw));
  io.AddMouseButtonEvent(ImGuiMouseButton_Left, false);
  static_cast<void>(ui.frame(draw));
  static_cast<void>(ui.frame(draw));
  check((first > 0.0F) && (height_of(low) > first) &&
            (height_of(low) == height_of(high)),
        "a mixed value is dragged as far as the pointer goes");
  editor_session().commandHistory.clear();
}

void check_live_sound(EditorUi &ui, World &world) {
  const Entity entity = world.create_scene_object();
  engine::runtime::AudioSourceComponent quiet{};
  quiet.volume = 0.25F;
  check(world.add_audio_source(entity, quiet), "an entity makes a sound");
  select_entity(entity, false);
  editor_session().playState = PlayState::Playing;
  editor_session().liveEditEnabled = true;
  const auto draw = []() { draw_inspector(1200.0F); };
  static_cast<void>(ui.frame(draw));
  const ImRect panel = inspector_window()->Rect();
  const ImVec2 volume = ui.find(
      panel,
      inspector_item({"Audio Source", "volume", "###row", "##box", "##value"}),
      draw);
  ImGuiIO &io = ImGui::GetIO();
  static_cast<void>(ui.point(volume, draw));
  io.AddMouseButtonEvent(ImGuiMouseButton_Left, true);
  static_cast<void>(ui.frame(draw));
  static_cast<void>(ui.point(ImVec2(volume.x + 60.0F, volume.y), draw));
  io.AddMouseButtonEvent(ImGuiMouseButton_Left, false);
  static_cast<void>(ui.frame(draw));
  engine::runtime::AudioSourceComponent now{};
  check(world.get_audio_source(entity, &now) && (now.volume > 0.25F) &&
            has_live_component_edit(entity, ComponentEditType::AudioSource) &&
            !editor_session().commandHistory.can_undo(),
        "Live Edit moves a playing sound's volume");
  const ImGuiID preview =
      inspector_item({"Audio Source", "Preview", "Preview"});
  const ImVec2 button = ui.find(panel, preview, draw);
  check((button.x > 0.0F) && GImGui->HoveredIdIsDisabled &&
            holds(ui.rest(button, draw), "Stop to hear it by itself"),
        "its Preview waits for Stop, and says so");
  editor_session().playState = PlayState::Stopped;
  editor_session().liveEditEnabled = false;
  reset_live_edit_state();
}

/// The category `field` of `type` stands under; "" for one that names none,
/// which stays with the row above it.
std::string category_of(const char *type, const char *field) {
  const FieldMetadata *const meta = find_field_metadata(type, field);
  const std::string category = (meta != nullptr) ? meta->category : "General";
  return (category == "General") ? std::string() : category;
}

/// Every row of every reflected type, those behind Advanced among them,
/// which stand among the others.
void check_one_heading_each() {
  const auto &registry = engine::core::global_type_registry();
  std::size_t headed = 0U;
  bool once = true;
  for (std::size_t t = 0U; t < registry.type_count(); ++t) {
    const engine::core::TypeDescriptor &type = *registry.type_at(t);
    std::vector<std::byte> instance(type.size);
    const FieldRows rows = field_rows(type, instance.data(), true);
    std::set<std::string> seen;
    std::string now;
    for (std::size_t i = 0U; i < rows.count; ++i) {
      const std::string own = category_of(type.name, rows.fields[i]->name);
      if (own.empty() || (own == now)) {
        continue;
      }
      now = own;
      if (!seen.insert(own).second) {
        std::fprintf(stderr, "%s heads %s twice\n", type.name, own.c_str());
        once = false;
      }
    }
    headed += (seen.size() > 1U) ? 1U : 0U;
  }
  check(once && (headed > 0U), "no component heads a category twice");
}

void check_mesh_order(EditorUi &ui, World &world) {
  const Entity entity = world.create_scene_object();
  check(world.add_mesh_component(entity, engine::runtime::MeshComponent{}),
        "an entity has a mesh");
  select_entity(entity, false);
  const std::string text = ui.frame([]() { draw_inspector(900.0F); });
  check(in_order(text, "Material", "Preset") &&
            in_order(text, "Preset", "Shader") &&
            in_order(text, "Shader", "Albedo"),
        "the preset stands between the material and what it sets");
  check(in_order(text, "Textures", "Capture Source") &&
            in_order(text, "Capture Source", "Rendering") &&
            in_order(text, "Rendering", "Render Layers") &&
            in_order(text, "Render Layers", "Cast Shadows"),
        "layers and shadows stand under a heading of their own, not under "
        "the textures");
}

/// How often `part` stands in `text`.
std::size_t count_of(const std::string &text, const std::string &part) {
  std::size_t count = 0U;
  for (std::size_t at = text.find(part); at != std::string::npos;
       at = text.find(part, at + part.size())) {
    ++count;
  }
  return count;
}

/// An entity named Arena whose kind, Nav Mesh Surface, is wider than its
/// column in a panel this narrow.
void check_narrow_header(EditorUi &ui, World &world) {
  const Entity entity = world.create_scene_object();
  engine::runtime::NameComponent name{};
  std::snprintf(name.name, sizeof(name.name), "Arena");
  check(world.add_name_component(entity, name) &&
            world.add_nav_mesh_surface(
                entity, engine::runtime::NavMeshSurfaceComponent{}),
        "an entity is a nav mesh surface");
  select_entity(entity, false);
  constexpr float kNarrow = 200.0F;
  const auto draw = []() {
    ImGui::SetNextWindowPos(ImVec2(0.0F, 0.0F));
    ImGui::SetNextWindowSize(ImVec2(kNarrow, 900.0F));
    draw_inspector_panel();
  };
  static_cast<void>(ui.frame(draw));
  const std::size_t shown = count_of(ui.frame(draw), "Nav Mesh Surface");
  const ImGuiWindow *window = inspector_window();
  const ImVec2 advanced =
      ui.find(ImRect(0.0F, 0.0F, kNarrow, 120.0F),
              ImGui::GetIDWithSeed("##advanced", nullptr, window->ID), draw,
              ImVec2(6.0F, 6.0F));
  check((advanced.x > 0.0F) && (window->ScrollMax.x == 0.0F),
        "the Advanced button stays inside a narrow panel");
  bool whole = false;
  for (float y = 40.0F; (y < 110.0F) && !whole; y += 6.0F) {
    whole = count_of(ui.rest(ImVec2(advanced.x - 40.0F, y), draw),
                     "Nav Mesh Surface") == (shown + 1U);
  }
  check(whole, "and the kind cut beside it is whole on hover");
}

void check_no_needless_scroll(EditorUi &ui, World &world) {
  const Entity entity = world.create_scene_object();
  select_entity(entity, false);
  const auto settle = [&ui](float height) {
    const auto draw = [height]() { draw_inspector(height); };
    static_cast<void>(ui.frame(draw));
    static_cast<void>(ui.frame(draw));
    static_cast<void>(ui.frame(draw));
    return inspector_window()->ScrollMax.y;
  };
  check(settle(900.0F) == 0.0F, "a tall Inspector does not scroll");
  // The height at which the last row just fits: the room below it, which
  // is 48 pixels here, taken away.
  const ImGuiWindow *window = inspector_window();
  const float rows = window->DC.CursorMaxPos.y - window->Pos.y - 48.0F +
                     window->WindowPadding.y;
  check((rows > 100.0F) && (rows < 800.0F), "the rows' height is known");
  check(settle(rows + 20.0F) == 0.0F,
        "an Inspector its rows just fit has no scroll bar");
  check(settle(rows - 40.0F) > 40.0F,
        "one they do not fit scrolls past the last of them");
}

} // namespace

int main() {
  EditorUi ui(1280.0F, 5600.0F);
  engine::runtime::ensure_runtime_reflection_registered();
  std::unique_ptr<World> world(new (std::nothrow) World());
  if (!ui.ready() || (world == nullptr)) {
    return 2;
  }
  editor_set_world(world.get());
  check_row_order(ui);
  check_switched_off_value(ui);
  check_multi_selection(ui, *world);
  check_mixed_drag(ui, *world);
  check_live_sound(ui, *world);
  check_one_heading_each();
  check_mesh_order(ui, *world);
  check_narrow_header(ui, *world);
  check_no_needless_scroll(ui, *world);
  check_every_row_has_its_own_id(ui, *world);
  editor_set_world(nullptr);
  return g_tests.finish("editor_inspector_rows");
}
