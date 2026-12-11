// Verifies the selection commands (editor/src/editor_selection_commands.h)
// through the console, as an agent's tool call reaches them (#1372):
// select replaces the selection with the entities it names, the last as
// the primary, each once however often it is named; a token that is not an
// id, an id of 0 or past 32 bits, or an id no entity has refuses the whole
// call and leaves the selection as it was; select with no ids clears it;
// and selection lists the members in pick order and returns their count.

#include "engine/core/console.h"
#include "engine/core/logging.h"
#include "engine/runtime/world.h"

#include "../test_harness.h"
#include "editor_selection_commands.h"
#include "editor_session.h"

#include <cstdio>
#include <initializer_list>
#include <memory>
#include <new>
#include <string>

namespace {

namespace ed = engine::editor;
namespace rt = engine::runtime;
using engine::core::ConsoleResult;
using engine::core::ConsoleValueType;

engine::tests::TestContext g_tests;

ConsoleResult run(const std::string &line) noexcept {
  ConsoleResult result{};
  static_cast<void>(engine::core::console_execute(line.c_str(), &result));
  return result;
}

rt::Entity add_named(rt::World &world, const char *name) noexcept {
  const rt::Entity entity = world.create_scene_object();
  rt::NameComponent component{};
  std::snprintf(component.name, sizeof(component.name), "%s", name);
  return ((entity != rt::kInvalidEntity) &&
          world.add_name_component(entity, component))
             ? entity
             : rt::kInvalidEntity;
}

/// True when the selection is exactly `expected`, in pick order, with the
/// last as the primary.
bool selection_is(std::initializer_list<rt::Entity> expected) noexcept {
  const ed::EditorSession &session = ed::editor_session();
  if (session.selectedEntityCount != expected.size()) {
    return false;
  }
  std::size_t i = 0U;
  for (const rt::Entity entity : expected) {
    if (session.selectedEntities[i] != entity) {
      return false;
    }
    ++i;
  }
  return (expected.size() == 0U)
             ? (ed::selected_entity() == rt::kInvalidEntity)
             : (ed::selected_entity() == *(expected.end() - 1));
}

std::string id_of(const rt::World &world, rt::Entity entity) {
  return std::to_string(world.persistent_id(entity));
}

} // namespace

int main() {
  std::unique_ptr<rt::World> world(new (std::nothrow) rt::World());
  if ((world == nullptr) || !engine::core::initialize_logging() ||
      !engine::core::initialize_console()) {
    return 1;
  }
  const rt::Entity lantern = add_named(*world, "Lantern");
  const rt::Entity crate = add_named(*world, "Crate");
  const rt::Entity torch = add_named(*world, "Torch");
  ed::editor_session().world = world.get();
  g_tests.check(ed::register_selection_commands(), "the commands register");
  g_tests.check(!ed::register_selection_commands(),
                "a second registration is refused");

  const std::string a = id_of(*world, lantern);
  const std::string b = id_of(*world, crate);
  const std::string c = id_of(*world, torch);

  ConsoleResult r = run("select " + a + " " + c);
  g_tests.check(r.ok && (r.type == ConsoleValueType::Integer) &&
                    (r.integer == 2) && selection_is({lantern, torch}),
                "select names the selection, the last the primary");

  r = run("select \"" + b + "," + a + ", " + b + "\"");
  g_tests.check(r.ok && (r.integer == 2) && selection_is({crate, lantern}),
                "a quoted list, an id named twice selected once where it first "
                "appears");

  r = run("selection");
  g_tests.check(r.ok && (r.type == ConsoleValueType::Integer) &&
                    (r.integer == 2),
                "selection returns how many are selected");
  char line[256] = {};
  bool listed = false;
  const std::size_t lines = engine::core::console_output_line_count();
  if (lines >= 2U) {
    engine::core::console_get_output_line(lines - 1U, line, sizeof(line));
    listed = std::string(line).find(a + " Lantern") != std::string::npos;
  }
  g_tests.check(listed, "selection lists the primary last, id then name");

  for (const std::string &bad :
       {std::string("select ") + a + " lamp", std::string("select 0"),
        std::string("select 4294967296"), std::string("select 12x"),
        std::string("select ") + a + " 999999"}) {
    r = run(bad);
    g_tests.check(r.ran && !r.ok && (r.error[0] != '\0') &&
                      selection_is({crate, lantern}),
                  "a call naming no entity is refused whole");
  }

  r = run("select");
  g_tests.check(r.ok && (r.integer == 0) && selection_is({}),
                "select with no ids clears the selection");
  r = run("selection");
  g_tests.check(r.ok && (r.integer == 0), "an empty selection counts 0");

  ed::editor_session().world = nullptr;
  r = run("select " + a);
  g_tests.check(r.ran && !r.ok, "select needs an attached World");

  engine::core::shutdown_console();
  engine::core::shutdown_logging();
  return g_tests.finish("editor_selection_commands");
}
