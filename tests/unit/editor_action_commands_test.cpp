// Verifies the action console commands (editor/src/editor_action_commands.h)
// through the console, as an agent's tool call reaches them (regression
// #1391): create makes what the creation menu makes -- a cube with its
// mesh and collider, named and selected, as one undo step -- and returns
// its persistent id; action runs an action-table row by id, so Undo and
// Redo take the cube away and bring it back and Duplicate copies the
// selection; actions lists every row; and an unknown name, a row that
// cannot run now, and a row that would wait on a person are refused, the
// last naming the command an agent runs instead where it has one.

#if defined(__clang__) && (defined(__x86_64__) || defined(__i386__)) &&        \
    !defined(__PRFCHWINTRIN_H)
#define __PRFCHWINTRIN_H // NOLINT(bugprone-reserved-identifier)
#endif

#include "imgui.h"

#include <cstring>
#include <memory>
#include <new>
#include <string>

#include "../test_harness.h"
#include "editor_action_commands.h"
#include "editor_session.h"
#include "editor_shortcuts.h"
#include "engine/core/console.h"
#include "engine/core/logging.h"
#include "engine/editor/editor.h"
#include "engine/runtime/world.h"

namespace {

namespace ed = engine::editor;
namespace rt = engine::runtime;
using engine::core::ConsoleResult;
using engine::core::ConsoleValueType;

engine::tests::TestContext g_tests;

void check(bool condition, const char *name) noexcept {
  g_tests.check(condition, name);
}

ConsoleResult run(const char *line) noexcept {
  ConsoleResult result{};
  static_cast<void>(engine::core::console_execute(line, &result));
  return result;
}

bool refused(const ConsoleResult &result, const char *mention) noexcept {
  return result.ran && !result.ok &&
         (std::strstr(result.error, mention) != nullptr);
}

rt::Entity by_id(const rt::World &world, std::int64_t id) noexcept {
  return world.find_entity_by_persistent_id(static_cast<rt::PersistentId>(id));
}

/// create makes the menu's cube, selected, and Undo and Redo through
/// action take it away and bring it back.
void check_create_undo_redo(rt::World &world) noexcept {
  const std::size_t before = world.alive_entity_count();
  const ConsoleResult created = run("create cube");
  check(created.ok && (created.type == ConsoleValueType::Integer),
        "create cube returns an id");
  const rt::Entity cube = by_id(world, created.integer);
  const rt::NameComponent *name = world.get_name_component_ptr(cube);
  check((cube != rt::kInvalidEntity) &&
            (world.get_mesh_component_ptr(cube) != nullptr) &&
            (world.get_collider_ptr(cube) != nullptr) && (name != nullptr) &&
            (std::strcmp(name->name, "Cube") == 0),
        "the cube has the menu's mesh, collider and name");
  check(ed::selected_entity() == cube, "the new cube is the selection");

  check(run("action edit.undo").ok &&
            (by_id(world, created.integer) == rt::kInvalidEntity) &&
            (world.alive_entity_count() == before),
        "edit.undo takes the cube away in one step");
  check(run("action edit.redo").ok &&
            (by_id(world, created.integer) != rt::kInvalidEntity),
        "edit.redo brings it back");

  ed::select_entity(by_id(world, created.integer), false);
  const std::size_t withCube = world.alive_entity_count();
  check(run("action edit.duplicate").ok &&
            (world.alive_entity_count() == withCube + 1U),
        "edit.duplicate copies the selection");
  check(run("create CAMERA").ok, "names match ignoring case");
  const ConsoleResult light = run("create point_light");
  check(light.ok &&
            world.has_point_light_component(by_id(world, light.integer)),
        "a name of two words is written with _");
}

/// Every refusal names why, and one that needs a person names the
/// command an agent runs instead.
void check_refusals() noexcept {
  check(refused(run("create teapot"), "teapot"),
        "create refuses a name the menu does not have");
  check(refused(run("action edit.nonsense"), "actions lists them"),
        "action refuses an unknown id");
  check(refused(run("action file.open_scene"), "scene_open"),
        "a file dialog is refused, naming scene_open");
  check(refused(run("action file.save_as"), "scene_save"),
        "Save As is refused, naming scene_save");
  check(refused(run("action entity.rename"), "entity_set"),
        "an inline rename is refused, naming entity_set");
  check(refused(run("action file.exit"), "unsaved-change check"),
        "Exit is refused: the editor closes only through its check");
  ed::clear_entity_selection();
  check(refused(run("action edit.delete"), "cannot run now"),
        "a row that cannot run now is refused");
}

} // namespace

int main() {
  static_cast<void>(engine::core::initialize_logging());
  if (!engine::core::initialize_console()) {
    return 1;
  }
  IMGUI_CHECKVERSION();
  ImGui::CreateContext();
  std::unique_ptr<rt::World> world(new (std::nothrow) rt::World());
  if (world == nullptr) {
    return 2;
  }
  ed::editor_set_world(world.get());
  check(ed::register_action_commands(), "the commands register");
  check(!ed::register_action_commands(), "a second registration is refused");

  const ConsoleResult listed = run("actions");
  check(listed.ok && (listed.type == ConsoleValueType::Integer) &&
            (static_cast<std::size_t>(listed.integer) ==
             ed::editor_shortcut_count()),
        "actions lists every row");

  check_create_undo_redo(*world);
  check_refusals();

  ed::editor_session().commandHistory.clear();
  ed::editor_set_world(nullptr);
  ImGui::DestroyContext();
  engine::core::shutdown_console();
  engine::core::shutdown_logging();
  return g_tests.finish("editor_action_commands");
}
