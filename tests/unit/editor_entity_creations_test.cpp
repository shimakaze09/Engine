// Verifies the creations the Entity menu, the Entities panel and the Scene
// view offer, through the commands they run: each one makes an entity of
// its name that carries what the name says and shows the symbol its row
// shows, stands above the point it is made at by the height its kind needs,
// and comes and goes as one undoable step, with the same identity; the
// first camera is the Main Camera; and a name is found however an agent
// writes it.

#include <cmath>
#include <cstdio>
#include <cstring>
#include <memory>
#include <new>

#include "../test_harness.h"
#include "editor_commands.h"
#include "editor_component_registry.h"
#include "editor_entity_creations.h"
#include "editor_entity_symbol.h"
#include "editor_session.h"
#include "engine/core/logging.h"
#include "engine/editor/editor.h"
#include "engine/math/transform.h"
#include "engine/runtime/world.h"

namespace {

using namespace engine::editor;
namespace rt = engine::runtime;

engine::tests::TestContext g_tests;

void check(bool condition, const char *what, const char *creation) noexcept {
  char name[160] = {};
  std::snprintf(name, sizeof(name), "%s: %s", creation, what);
  g_tests.check(condition, name);
}

/// The name an entity of `creation` takes in an empty scene.
const char *first_name(const EntityCreation &creation) noexcept {
  return (creation.kind == EntityCreation::Kind::Camera) ? "Main Camera"
                                                         : creation.name;
}

bool carries(const EntityCreation &creation, rt::Entity entity) noexcept {
  switch (creation.kind) {
  case EntityCreation::Kind::Primitive:
    return has_component_of_type(ComponentEditType::Mesh, entity) &&
           has_component_of_type(ComponentEditType::Collider, entity);
  case EntityCreation::Kind::Component:
    return has_component_of_type(creation.component, entity);
  case EntityCreation::Kind::Camera:
    return has_component_of_type(ComponentEditType::Camera, entity);
  case EntityCreation::Kind::Empty:
  default:
    return true;
  }
}

/// Makes `creation` at (4, 1, -2) in an empty World.
void check_creation(const EntityCreation &creation) {
  const std::unique_ptr<rt::World> world(new (std::nothrow) rt::World());
  if (world == nullptr) {
    check(false, "a World", creation.name);
    return;
  }
  editor_set_world(world.get());
  EntitySpawnPlacement placement{};
  placement.hasPosition = true;
  placement.position = engine::math::Vec3(4.0F, 1.0F, -2.0F);
  const rt::Entity made = execute_entity_creation(creation, placement);
  check(world->is_alive(made), "it is made", creation.name);
  if (!world->is_alive(made)) {
    editor_set_world(nullptr);
    return;
  }
  const rt::PersistentId id = world->persistent_id(made);
  char label[kEntityLabelSize] = {};
  entity_display_label(*world, made, label, sizeof(label));
  if (creation.kind != EntityCreation::Kind::Empty) {
    check(std::strcmp(label, first_name(creation)) == 0,
          "it has the row's name", creation.name);
    check(entity_type_symbol(entity_type_facts(*world, made)) ==
              creation.symbol,
          "it shows the row's symbol", creation.name);
  }
  check(carries(creation, made), "it carries what its name says",
        creation.name);
  rt::Transform transform{};
  static_cast<void>(world->get_transform(made, &transform));
  if (creation.kind == EntityCreation::Kind::Component) {
    check(std::fabs(transform.position.y - (1.0F + creation.height)) < 1e-4F,
          "it stands above the point by the height its kind needs",
          creation.name);
  }

  CommandHistory &history = editor_session().commandHistory;
  history.undo();
  check((world->alive_entity_count() == 0U) && !history.can_undo(),
        "one Undo takes it away", creation.name);
  history.redo();
  const rt::Entity again = world->find_entity_by_persistent_id(id);
  check(world->is_alive(again) && carries(creation, again),
        "Redo brings the same one back, as it was", creation.name);
  history.clear();
  editor_set_world(nullptr);
}

void check_names() noexcept {
  check((find_entity_creation("Point Light") != nullptr) &&
            (find_entity_creation("point_light") ==
             find_entity_creation("Point Light")) &&
            (find_entity_creation("POINT LIGHT") ==
             find_entity_creation("Point Light")),
        "found in any case, '_' for a space", "Point Light");
  check((find_entity_creation("Point") == nullptr) &&
            (find_entity_creation("Point Lights") == nullptr) &&
            (find_entity_creation("") == nullptr) &&
            (find_entity_creation(nullptr) == nullptr),
        "no other name finds one", "Point Light");
  for (const EntityCreation &creation : entity_creations()) {
    check(find_entity_creation(creation.name) == &creation,
          "its name is its own", creation.name);
  }
}

void check_second_camera() {
  const std::unique_ptr<rt::World> world(new (std::nothrow) rt::World());
  if (world == nullptr) {
    return;
  }
  editor_set_world(world.get());
  static_cast<void>(execute_camera_create());
  const rt::Entity second = execute_camera_create();
  char label[kEntityLabelSize] = {};
  entity_display_label(*world, second, label, sizeof(label));
  check(std::strcmp(label, "Camera") == 0,
        "beside a Main Camera it is named Camera", "Camera");
  editor_session().commandHistory.clear();
  editor_set_world(nullptr);
}

} // namespace

int main() {
  static_cast<void>(engine::core::initialize_logging());
  check_names();
  for (const EntityCreation &creation : entity_creations()) {
    check_creation(creation);
  }
  check_second_camera();
  engine::core::shutdown_logging();
  return g_tests.finish("editor_entity_creations");
}
