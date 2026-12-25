// Verifies editor command history ownership behavior.

#include "editor_commands.h"
#include "editor_transform_util.h"
#include "engine/content/asset_metadata.h"
#include "engine/core/logging.h"
#include "engine/editor/command_history.h"
#include "engine/math/transform.h"
#include "engine/physics/primitive_hulls.h"
#include "engine/runtime/physics_bridge.h"
#include "engine/runtime/world.h"

#include <cmath>
#include <cstdio>
#include <cstring>
#include <memory>
#include <new>
#include <type_traits>

namespace {

int g_liveCommands = 0;
int g_destroyedCommands = 0;
int g_executeCount = 0;
int g_undoCount = 0;
int g_redoCount = 0;
/// Bytes each CountingCommand reports to the history's budget.
std::size_t g_commandBytes = 100U;
int g_historyWarnings = 0;

void count_history_warning(engine::core::LogLevel level, const char *channel,
                           const char *message, void * /*userData*/) noexcept {
  if ((level == engine::core::LogLevel::Warning) && (channel != nullptr) &&
      (std::strcmp(channel, "editor") == 0) && (message != nullptr) &&
      (std::strstr(message, "undo history is full") != nullptr)) {
    ++g_historyWarnings;
  }
}

void reset_counts() noexcept {
  g_liveCommands = 0;
  g_destroyedCommands = 0;
  g_executeCount = 0;
  g_undoCount = 0;
  g_redoCount = 0;
}

struct CountingCommand final : engine::editor::EditorCommand {
  CountingCommand() noexcept { ++g_liveCommands; }

  ~CountingCommand() override {
    --g_liveCommands;
    ++g_destroyedCommands;
  }

  bool execute() noexcept override {
    ++g_executeCount;
    return true;
  }

  bool undo() noexcept override {
    ++g_undoCount;
    return true;
  }

  bool redo() noexcept override {
    ++g_redoCount;
    return true;
  }

  std::size_t memory_bytes() const noexcept override { return g_commandBytes; }
};

engine::editor::EditorCommand *make_command() noexcept {
  return new (std::nothrow) CountingCommand();
}

/// Returns whether two editor-transform scalar values match tightly.
bool nearly_equal(float lhs, float rhs) noexcept {
  return std::fabs(lhs - rhs) <= 0.0001F;
}

/// Returns whether two transform matrices represent the same affine mapping.
bool matrices_nearly_equal(const engine::math::Mat4 &lhs,
                           const engine::math::Mat4 &rhs) noexcept {
  for (std::size_t column = 0U; column < 4U; ++column) {
    if (!nearly_equal(lhs.columns[column].x, rhs.columns[column].x) ||
        !nearly_equal(lhs.columns[column].y, rhs.columns[column].y) ||
        !nearly_equal(lhs.columns[column].z, rhs.columns[column].z) ||
        !nearly_equal(lhs.columns[column].w, rhs.columns[column].w)) {
      return false;
    }
  }
  return true;
}

/// Verifies a parented gizmo world matrix converts back to local TRS and
/// preserves the selected object's parent identity.
int check_parented_gizmo_world_to_local_conversion() noexcept {
  constexpr float kHalfPi = 1.57079632679F;
  const engine::math::Mat4 parentWorld = engine::math::compose_trs(
      engine::math::Vec3(10.0F, -2.0F, 5.0F),
      engine::math::from_axis_angle(engine::math::Vec3(0.0F, 0.0F, 1.0F),
                                    kHalfPi),
      engine::math::Vec3(2.0F, 2.0F, 2.0F));

  engine::runtime::Transform expected{};
  expected.position = engine::math::Vec3(4.0F, -1.0F, 2.0F);
  expected.rotation = engine::math::from_axis_angle(
      engine::math::Vec3(0.0F, 1.0F, 0.0F), kHalfPi);
  expected.scale = engine::math::Vec3(0.5F, 1.5F, 2.0F);
  expected.parentId = 77U;

  const engine::math::Mat4 expectedLocalMatrix = engine::math::compose_trs(
      expected.position, expected.rotation, expected.scale);
  const engine::math::Mat4 manipulatedWorld =
      engine::math::mul(parentWorld, expectedLocalMatrix);

  engine::runtime::Transform converted{};
  if (!engine::editor::world_matrix_to_local_transform(
          manipulatedWorld, &parentWorld, expected, &converted)) {
    return 1;
  }
  if (converted.parentId != expected.parentId) {
    return 2;
  }

  const engine::math::Mat4 convertedLocalMatrix = engine::math::compose_trs(
      converted.position, converted.rotation, converted.scale);
  return matrices_nearly_equal(convertedLocalMatrix, expectedLocalMatrix) ? 0
                                                                          : 3;
}

int check_destructor_releases_commands() noexcept {
  reset_counts();
  {
    engine::editor::CommandHistory history{};
    history.execute(make_command());
    history.execute(make_command());
    if (g_liveCommands != 2) {
      return 10;
    }
  }

  if ((g_liveCommands != 0) || (g_destroyedCommands != 2)) {
    return 11;
  }
  return 0;
}

int check_redo_entries_are_released() noexcept {
  reset_counts();
  {
    engine::editor::CommandHistory history{};
    history.execute(make_command());
    history.execute(make_command());
    history.undo();
    if (!history.can_redo()) {
      return 20;
    }

    history.execute(make_command());
    if (history.can_redo()) {
      return 21;
    }
    if ((g_liveCommands != 2) || (g_destroyedCommands != 1)) {
      return 22;
    }
  }

  if ((g_liveCommands != 0) || (g_destroyedCommands != 3)) {
    return 23;
  }
  return 0;
}

/// Far more edits than the old 64-slot ring held all stay undoable, in
/// order, and none is dropped.
int check_history_holds_past_the_old_cap() noexcept {
  reset_counts();
  constexpr int kEdits = 1000;
  {
    engine::editor::CommandHistory history{};
    for (int i = 0; i < kEdits; ++i) {
      if (!history.execute(make_command())) {
        return 30;
      }
    }
    if ((g_liveCommands != kEdits) || (g_destroyedCommands != 0) ||
        (history.command_count() != static_cast<std::size_t>(kEdits)) ||
        (history.evicted_count() != 0U) ||
        (history.used_bytes() != static_cast<std::size_t>(kEdits) * 100U)) {
      return 31;
    }
    int undone = 0;
    while (history.undo()) {
      ++undone;
    }
    if ((undone != kEdits) || (g_undoCount != kEdits)) {
      return 32;
    }
  }
  if ((g_liveCommands != 0) || (g_destroyedCommands != kEdits)) {
    return 33;
  }
  return 0;
}

/// Past its byte budget the history drops the oldest command, says so
/// once per history, keeps exactly what fits, and always keeps the newest
/// even when it alone is over budget; a smaller budget applies at once.
int check_budget_eviction_releases_oldest_command() noexcept {
  reset_counts();
  if (!engine::core::initialize_logging() ||
      !engine::core::log_register_sink(&count_history_warning, nullptr)) {
    return 34;
  }
  g_historyWarnings = 0;
  int result = 0;
  {
    engine::editor::CommandHistory history{};
    history.set_budget_bytes(1000U);
    for (int i = 0; i < 11; ++i) {
      history.execute(make_command());
    }
    if ((g_liveCommands != 10) || (g_destroyedCommands != 1) ||
        (history.evicted_count() != 1U) || (history.used_bytes() != 1000U) ||
        (g_historyWarnings != 1)) {
      result = 35;
    }
    for (int i = 0; (result == 0) && (i < 5); ++i) {
      history.execute(make_command());
    }
    if ((result == 0) &&
        ((g_liveCommands != 10) || (history.evicted_count() != 6U) ||
         (g_historyWarnings != 1))) {
      result = 36;
    }
    int undone = 0;
    while ((result == 0) && history.undo()) {
      ++undone;
    }
    if ((result == 0) && (undone != 10)) {
      result = 37;
    }

    history.clear();
    history.set_budget_bytes(1000U);
    g_commandBytes = 5000U;
    if ((result == 0) &&
        (!history.execute(make_command()) || !history.can_undo() ||
         (history.command_count() != 1U))) {
      result = 38;
    }
    g_commandBytes = 100U;
    for (int i = 0; (result == 0) && (i < 8); ++i) {
      history.execute(make_command());
    }
    if ((result == 0) &&
        ((history.command_count() != 8U) || (g_historyWarnings != 2))) {
      result = 39; // the over-budget command went, warned once more
    }
    history.set_budget_bytes(300U);
    if ((result == 0) &&
        ((history.command_count() != 3U) || (history.used_bytes() != 300U))) {
      result = 40;
    }
  }
  g_commandBytes = 100U;
  engine::core::log_unregister_sink(&count_history_warning, nullptr);
  engine::core::shutdown_logging();
  return result;
}

int check_undo_redo_dispatch() noexcept {
  reset_counts();
  engine::editor::CommandHistory history{};
  history.execute(make_command());

  if ((g_executeCount != 1) || !history.can_undo() || history.can_redo()) {
    return 40;
  }

  history.undo();
  if ((g_undoCount != 1) || history.can_undo() || !history.can_redo()) {
    return 41;
  }

  history.redo();
  if ((g_redoCount != 1) || !history.can_undo() || history.can_redo()) {
    return 42;
  }
  return 0;
}

/// Undo and redo must not target a replacement entity that reuses the slot.
int check_component_command_rejects_recycled_entity() noexcept {
  using engine::editor::ComponentEditCommand;
  using engine::editor::ComponentEditSnapshot;
  using engine::editor::ComponentEditType;
  using engine::runtime::Entity;
  using engine::runtime::NameComponent;
  using engine::runtime::World;

  std::unique_ptr<World> world(new (std::nothrow) World());
  if (world == nullptr) {
    return 50;
  }

  auto &session = engine::editor::editor_session();
  World *const previousWorld = session.world;
  session.world = world.get();
  const auto finish = [&session, previousWorld](int result) noexcept {
    session.world = previousWorld;
    return result;
  };

  const Entity original = world->create_entity();
  if (original == engine::runtime::kInvalidEntity) {
    return finish(51);
  }

  ComponentEditSnapshot added{};
  std::snprintf(added.name.name, sizeof(added.name.name), "%s", "Original");
  auto *command = new (std::nothrow) ComponentEditCommand();
  if (command == nullptr) {
    return finish(52);
  }
  command->entity = original;
  command->type = ComponentEditType::Name;
  command->beforeExists = false;
  command->afterExists = true;
  command->after = added;

  engine::editor::CommandHistory history{};
  history.execute(command);

  NameComponent current{};
  if (!world->get_name_component(original, &current) ||
      (std::strcmp(current.name, "Original") != 0)) {
    return finish(53);
  }
  if (!world->destroy_entity(original)) {
    return finish(54);
  }

  const Entity replacement = world->create_entity();
  if ((replacement == engine::runtime::kInvalidEntity) ||
      (replacement.index != original.index) ||
      (replacement.generation == original.generation)) {
    return finish(55);
  }

  NameComponent replacementName{};
  std::snprintf(replacementName.name, sizeof(replacementName.name), "%s",
                "Replacement");
  if (!world->add_name_component(replacement, replacementName)) {
    return finish(56);
  }

  history.undo();
  NameComponent afterUndo{};
  if (!world->get_name_component(replacement, &afterUndo) ||
      (std::strcmp(afterUndo.name, "Replacement") != 0)) {
    return finish(57);
  }

  history.redo();
  NameComponent afterRedo{};
  if (!world->get_name_component(replacement, &afterRedo) ||
      (std::strcmp(afterRedo.name, "Replacement") != 0)) {
    return finish(58);
  }

  return finish(0);
}

/// Commands that captured a persistent id must re-target the entity after
/// it is destroyed and re-created under the same persistent id.
int check_commands_resolve_persistent_id_after_recreate() noexcept {
  using engine::editor::ComponentEditCommand;
  using engine::editor::ComponentEditSnapshot;
  using engine::editor::ComponentEditType;
  using engine::editor::TransformEditCommand;
  using engine::runtime::Entity;
  using engine::runtime::NameComponent;
  using engine::runtime::Transform;
  using engine::runtime::World;

  std::unique_ptr<World> world(new (std::nothrow) World());
  if (world == nullptr) {
    return 60;
  }

  auto &session = engine::editor::editor_session();
  World *const previousWorld = session.world;
  session.world = world.get();
  const auto finish = [&session, previousWorld](int result) noexcept {
    session.world = previousWorld;
    return result;
  };

  const Entity first = world->create_scene_object();
  if (first == engine::runtime::kInvalidEntity) {
    return finish(61);
  }
  const engine::runtime::PersistentId persistentId =
      world->persistent_id(first);
  if (persistentId == engine::runtime::kInvalidPersistentId) {
    return finish(62);
  }

  ComponentEditSnapshot added{};
  std::snprintf(added.name.name, sizeof(added.name.name), "%s", "Tracked");
  auto *nameCommand = new (std::nothrow) ComponentEditCommand();
  if (nameCommand == nullptr) {
    return finish(63);
  }
  nameCommand->entity = first;
  nameCommand->persistentId = persistentId;
  nameCommand->type = ComponentEditType::Name;
  nameCommand->beforeExists = false;
  nameCommand->afterExists = true;
  nameCommand->after = added;

  engine::editor::CommandHistory history{};
  history.execute(nameCommand);

  auto *transformCommand = new (std::nothrow) TransformEditCommand();
  if (transformCommand == nullptr) {
    return finish(64);
  }
  transformCommand->entity = first;
  transformCommand->persistentId = persistentId;
  transformCommand->oldTransform = Transform{};
  transformCommand->newTransform.position =
      engine::math::Vec3(1.0F, 2.0F, 3.0F);
  history.execute(transformCommand);

  Transform moved{};
  if (!world->get_transform(first, &moved) ||
      (moved.position.x != 1.0F) || (moved.position.y != 2.0F) ||
      (moved.position.z != 3.0F)) {
    return finish(65);
  }

  if (!world->destroy_entity(first)) {
    return finish(66);
  }
  Transform displaced{};
  displaced.position = engine::math::Vec3(9.0F, 9.0F, 9.0F);
  const Entity second =
      world->create_scene_object_with_persistent_id(persistentId, displaced);
  if ((second == engine::runtime::kInvalidEntity) ||
      (second.generation == first.generation)) {
    return finish(67);
  }

  history.undo();
  Transform reverted{};
  if (!world->get_transform(second, &reverted) ||
      (reverted.position.x != 0.0F) || (reverted.position.y != 0.0F) ||
      (reverted.position.z != 0.0F)) {
    return finish(68);
  }

  history.undo();
  NameComponent afterUndo{};
  if (world->get_name_component(second, &afterUndo)) {
    return finish(69);
  }

  history.redo();
  NameComponent afterRedo{};
  if (!world->get_name_component(second, &afterRedo) ||
      (std::strcmp(afterRedo.name, "Tracked") != 0)) {
    return finish(70);
  }

  return finish(0);
}

/// A reparent command must keep targeting its child across the child being
/// destroyed and re-created under the same persistent id.
int check_reparent_resolves_persistent_id_after_recreate() noexcept {
  using engine::editor::ReparentCommand;
  using engine::runtime::Entity;
  using engine::runtime::Transform;
  using engine::runtime::World;

  std::unique_ptr<World> world(new (std::nothrow) World());
  if (world == nullptr) {
    return 80;
  }

  auto &session = engine::editor::editor_session();
  World *const previousWorld = session.world;
  session.world = world.get();
  const auto finish = [&session, previousWorld](int result) noexcept {
    session.world = previousWorld;
    return result;
  };

  const Entity parent = world->create_scene_object();
  const Entity child = world->create_scene_object();
  if ((parent == engine::runtime::kInvalidEntity) ||
      (child == engine::runtime::kInvalidEntity)) {
    return finish(81);
  }
  const engine::runtime::PersistentId parentId = world->persistent_id(parent);
  const engine::runtime::PersistentId childId = world->persistent_id(child);

  auto *command = new (std::nothrow) ReparentCommand();
  if (command == nullptr) {
    return finish(82);
  }
  command->child = child;
  command->childPersistentId = childId;
  command->before.parentId = engine::runtime::kInvalidPersistentId;
  command->after.parentId = parentId;

  engine::editor::CommandHistory history{};
  history.execute(command);

  Transform linked{};
  if (!world->get_transform(child, &linked) ||
      (linked.parentId != parentId)) {
    return finish(83);
  }

  if (!world->destroy_entity(child)) {
    return finish(84);
  }
  Transform prelinked{};
  prelinked.parentId = parentId;
  const Entity rebuilt =
      world->create_scene_object_with_persistent_id(childId, prelinked);
  if ((rebuilt == engine::runtime::kInvalidEntity) ||
      (rebuilt.generation == child.generation)) {
    return finish(85);
  }

  history.undo();
  Transform unlinked{};
  if (!world->get_transform(rebuilt, &unlinked) ||
      (unlinked.parentId != engine::runtime::kInvalidPersistentId)) {
    return finish(86);
  }

  history.redo();
  Transform relinked{};
  if (!world->get_transform(rebuilt, &relinked) ||
      (relinked.parentId != parentId)) {
    return finish(87);
  }

  return finish(0);
}

/// Entity creation must be undoable and must redo under the same
/// persistent id with its default name intact.
int check_entity_create_undo_redo() noexcept {
  using engine::editor::EntityCreateCommand;
  using engine::runtime::Entity;
  using engine::runtime::NameComponent;
  using engine::runtime::World;

  std::unique_ptr<World> world(new (std::nothrow) World());
  if (world == nullptr) {
    return 90;
  }

  auto &session = engine::editor::editor_session();
  World *const previousWorld = session.world;
  session.world = world.get();
  const auto finish = [&session, previousWorld](int result) noexcept {
    session.world = previousWorld;
    return result;
  };

  auto *command = new (std::nothrow) EntityCreateCommand();
  if (command == nullptr) {
    return finish(91);
  }
  engine::editor::CommandHistory history{};
  history.execute(command);

  const engine::runtime::PersistentId persistentId = command->persistentId;
  const Entity created = world->find_entity_by_persistent_id(persistentId);
  if ((created == engine::runtime::kInvalidEntity) ||
      (world->alive_entity_count() != 1U)) {
    return finish(92);
  }

  char expectedName[64] = {};
  std::snprintf(expectedName, sizeof(expectedName), "Entity_%u",
                created.index);
  NameComponent createdName{};
  if (!world->get_name_component(created, &createdName) ||
      (std::strcmp(createdName.name, expectedName) != 0)) {
    return finish(93);
  }

  history.undo();
  if ((world->alive_entity_count() != 0U) ||
      (world->find_entity_by_persistent_id(persistentId) !=
       engine::runtime::kInvalidEntity)) {
    return finish(94);
  }

  history.redo();
  const Entity redone = world->find_entity_by_persistent_id(persistentId);
  if ((redone == engine::runtime::kInvalidEntity) ||
      (world->alive_entity_count() != 1U)) {
    return finish(95);
  }
  NameComponent redoneName{};
  if (!world->get_name_component(redone, &redoneName) ||
      (std::strcmp(redoneName.name, expectedName) != 0)) {
    return finish(96);
  }

  return finish(0);
}

/// Deleting a parented subtree must restore every member, component
/// values, and parent links on undo — under the original persistent ids.
int check_entity_delete_restores_subtree() noexcept {
  using engine::editor::EntityDeleteCommand;
  using engine::runtime::Entity;
  using engine::runtime::MeshComponent;
  using engine::runtime::NameComponent;
  using engine::runtime::Transform;
  using engine::runtime::World;

  std::unique_ptr<World> world(new (std::nothrow) World());
  if (world == nullptr) {
    return 100;
  }

  auto &session = engine::editor::editor_session();
  World *const previousWorld = session.world;
  session.world = world.get();
  const auto finish = [&session, previousWorld](int result) noexcept {
    session.world = previousWorld;
    return result;
  };

  const Entity parent = world->create_scene_object();
  if (parent == engine::runtime::kInvalidEntity) {
    return finish(101);
  }
  NameComponent parentName{};
  std::snprintf(parentName.name, sizeof(parentName.name), "%s", "Parent");
  MeshComponent parentMesh{};
  parentMesh.meshAssetId = 42ULL;
  parentMesh.albedo = engine::math::Vec3(0.25F, 0.5F, 0.75F);
  if (!world->add_name_component(parent, parentName) ||
      !world->add_mesh_component(parent, parentMesh)) {
    return finish(102);
  }
  const engine::runtime::PersistentId parentId = world->persistent_id(parent);

  Transform childTransform{};
  childTransform.parentId = parentId;
  childTransform.position = engine::math::Vec3(1.0F, 2.0F, 3.0F);
  const Entity child = world->create_scene_object(childTransform);
  if (child == engine::runtime::kInvalidEntity) {
    return finish(103);
  }
  NameComponent childName{};
  std::snprintf(childName.name, sizeof(childName.name), "%s", "Child");
  if (!world->add_name_component(child, childName)) {
    return finish(104);
  }
  const engine::runtime::PersistentId childId = world->persistent_id(child);

  Transform grandTransform{};
  grandTransform.parentId = childId;
  const Entity grand = world->create_scene_object(grandTransform);
  if (grand == engine::runtime::kInvalidEntity) {
    return finish(105);
  }
  const engine::runtime::PersistentId grandId = world->persistent_id(grand);

  EntityDeleteCommand *const command =
      engine::editor::build_entity_delete_command(parent);
  if ((command == nullptr) || (command->recordCount != 3U)) {
    delete command;
    return finish(106);
  }

  engine::editor::CommandHistory history{};
  history.execute(command);
  if (world->alive_entity_count() != 0U) {
    return finish(107);
  }

  history.undo();
  if (world->alive_entity_count() != 3U) {
    return finish(108);
  }
  const Entity restoredParent = world->find_entity_by_persistent_id(parentId);
  const Entity restoredChild = world->find_entity_by_persistent_id(childId);
  const Entity restoredGrand = world->find_entity_by_persistent_id(grandId);
  if ((restoredParent == engine::runtime::kInvalidEntity) ||
      (restoredChild == engine::runtime::kInvalidEntity) ||
      (restoredGrand == engine::runtime::kInvalidEntity)) {
    return finish(109);
  }

  NameComponent restoredParentName{};
  MeshComponent restoredMesh{};
  if (!world->get_name_component(restoredParent, &restoredParentName) ||
      (std::strcmp(restoredParentName.name, "Parent") != 0) ||
      !world->get_mesh_component(restoredParent, &restoredMesh) ||
      (restoredMesh.meshAssetId != 42ULL) ||
      (restoredMesh.albedo.x != 0.25F) || (restoredMesh.albedo.y != 0.5F) ||
      (restoredMesh.albedo.z != 0.75F)) {
    return finish(110);
  }

  NameComponent restoredChildName{};
  Transform restoredChildTransform{};
  if (!world->get_name_component(restoredChild, &restoredChildName) ||
      (std::strcmp(restoredChildName.name, "Child") != 0) ||
      !world->get_transform(restoredChild, &restoredChildTransform) ||
      (restoredChildTransform.parentId != parentId) ||
      (restoredChildTransform.position.x != 1.0F) ||
      (restoredChildTransform.position.y != 2.0F) ||
      (restoredChildTransform.position.z != 3.0F)) {
    return finish(111);
  }

  Transform restoredGrandTransform{};
  if (!world->get_transform(restoredGrand, &restoredGrandTransform) ||
      (restoredGrandTransform.parentId != childId)) {
    return finish(112);
  }

  history.redo();
  if ((world->alive_entity_count() != 0U) ||
      (world->find_entity_by_persistent_id(parentId) !=
       engine::runtime::kInvalidEntity)) {
    return finish(113);
  }

  history.undo();
  if (world->alive_entity_count() != 3U) {
    return finish(114);
  }
  Transform secondRestore{};
  const Entity childAgain = world->find_entity_by_persistent_id(childId);
  if ((childAgain == engine::runtime::kInvalidEntity) ||
      !world->get_transform(childAgain, &secondRestore) ||
      (secondRestore.parentId != parentId)) {
    return finish(115);
  }

  return finish(0);
}

/// An asset-spawn create command must place the entity at the requested
/// transform with its mesh reference, and restore both on redo.
int check_entity_create_with_mesh_payload() noexcept {
  using engine::editor::EntityCreateCommand;
  using engine::runtime::Entity;
  using engine::runtime::MeshComponent;
  using engine::runtime::Transform;
  using engine::runtime::World;

  std::unique_ptr<World> world(new (std::nothrow) World());
  if (world == nullptr) {
    return 130;
  }

  auto &session = engine::editor::editor_session();
  World *const previousWorld = session.world;
  session.world = world.get();
  const auto finish = [&session, previousWorld](int result) noexcept {
    session.world = previousWorld;
    return result;
  };

  auto *command = new (std::nothrow) EntityCreateCommand();
  if (command == nullptr) {
    return finish(131);
  }
  command->transform.position = engine::math::Vec3(4.0F, 0.0F, -2.0F);
  std::snprintf(command->name.name, sizeof(command->name.name), "%s", "rock");
  command->hasMesh = true;
  command->mesh.meshAssetId = 777ULL;

  engine::editor::CommandHistory history{};
  history.execute(command);

  const engine::runtime::PersistentId persistentId = command->persistentId;
  const Entity created = world->find_entity_by_persistent_id(persistentId);
  if (created == engine::runtime::kInvalidEntity) {
    return finish(132);
  }
  Transform placed{};
  MeshComponent meshComponent{};
  if (!world->get_transform(created, &placed) ||
      (placed.position.x != 4.0F) || (placed.position.y != 0.0F) ||
      (placed.position.z != -2.0F) ||
      !world->get_mesh_component(created, &meshComponent) ||
      (meshComponent.meshAssetId != 777ULL)) {
    return finish(133);
  }

  history.undo();
  if (world->alive_entity_count() != 0U) {
    return finish(134);
  }

  history.redo();
  const Entity redone = world->find_entity_by_persistent_id(persistentId);
  Transform redonePlaced{};
  MeshComponent redoneMesh{};
  if ((redone == engine::runtime::kInvalidEntity) ||
      !world->get_transform(redone, &redonePlaced) ||
      (redonePlaced.position.x != 4.0F) ||
      !world->get_mesh_component(redone, &redoneMesh) ||
      (redoneMesh.meshAssetId != 777ULL)) {
    return finish(135);
  }

  return finish(0);
}

/// A create-then-edit history chain must survive full undo and redo even
/// though redo re-creates the entity with a fresh generation.
int check_create_edit_chain_survives_undo_redo() noexcept {
  using engine::editor::ComponentEditCommand;
  using engine::editor::ComponentEditSnapshot;
  using engine::editor::ComponentEditType;
  using engine::editor::EntityCreateCommand;
  using engine::runtime::Entity;
  using engine::runtime::NameComponent;
  using engine::runtime::World;

  std::unique_ptr<World> world(new (std::nothrow) World());
  if (world == nullptr) {
    return 120;
  }

  auto &session = engine::editor::editor_session();
  World *const previousWorld = session.world;
  session.world = world.get();
  const auto finish = [&session, previousWorld](int result) noexcept {
    session.world = previousWorld;
    return result;
  };

  auto *createCommand = new (std::nothrow) EntityCreateCommand();
  if (createCommand == nullptr) {
    return finish(121);
  }
  engine::editor::CommandHistory history{};
  history.execute(createCommand);

  const engine::runtime::PersistentId persistentId =
      createCommand->persistentId;
  const Entity created = world->find_entity_by_persistent_id(persistentId);
  if (created == engine::runtime::kInvalidEntity) {
    return finish(122);
  }

  ComponentEditSnapshot before{};
  if (!engine::editor::capture_component_snapshot(ComponentEditType::Name,
                                                  created, &before)) {
    return finish(123);
  }
  ComponentEditSnapshot after{};
  std::snprintf(after.name.name, sizeof(after.name.name), "%s", "Renamed");
  auto *renameCommand = new (std::nothrow) ComponentEditCommand();
  if (renameCommand == nullptr) {
    return finish(124);
  }
  renameCommand->entity = created;
  renameCommand->persistentId = persistentId;
  renameCommand->type = ComponentEditType::Name;
  renameCommand->beforeExists = true;
  renameCommand->before = before;
  renameCommand->afterExists = true;
  renameCommand->after = after;
  history.execute(renameCommand);

  history.undo();
  history.undo();
  if (world->alive_entity_count() != 0U) {
    return finish(125);
  }

  history.redo();
  history.redo();
  const Entity redone = world->find_entity_by_persistent_id(persistentId);
  NameComponent finalName{};
  if ((redone == engine::runtime::kInvalidEntity) ||
      (world->alive_entity_count() != 1U) ||
      !world->get_name_component(redone, &finalName) ||
      (std::strcmp(finalName.name, "Renamed") != 0)) {
    return finish(126);
  }

  return finish(0);
}

/// A foliage-instance structural edit recorded as before/after snapshots
/// must undo back to the original instance list and redo the change.
int check_foliage_instance_edit_round_trip() noexcept {
  using engine::editor::ComponentEditCommand;
  using engine::editor::ComponentEditSnapshot;
  using engine::editor::ComponentEditType;
  using engine::runtime::Entity;
  using engine::runtime::FoliagePatchComponent;
  using engine::runtime::World;

  std::unique_ptr<World> world(new (std::nothrow) World());
  if (world == nullptr) {
    return 140;
  }

  auto &session = engine::editor::editor_session();
  World *const previousWorld = session.world;
  session.world = world.get();
  const auto finish = [&session, previousWorld](int result) noexcept {
    session.world = previousWorld;
    return result;
  };

  const Entity entity = world->create_scene_object();
  if (entity == engine::runtime::kInvalidEntity) {
    return finish(141);
  }

  FoliagePatchComponent original{};
  original.instanceCount = 2U;
  original.instances[0].offset = engine::math::Vec3(1.0F, 0.0F, 0.0F);
  original.instances[0].scale = 0.5F;
  original.instances[1].offset = engine::math::Vec3(0.0F, 0.0F, 2.0F);
  original.instances[1].scale = 0.75F;
  if (!world->add_foliage_patch_component(entity, original)) {
    return finish(142);
  }

  ComponentEditSnapshot before{};
  if (!engine::editor::capture_component_snapshot(
          ComponentEditType::FoliagePatch, entity, &before)) {
    return finish(143);
  }
  ComponentEditSnapshot after = before;
  after.foliagePatch.instances[0] = after.foliagePatch.instances[1];
  after.foliagePatch.instanceCount = 1U;
  after.foliagePatch.instances[1] = engine::runtime::FoliageInstance{};

  auto *command = new (std::nothrow) ComponentEditCommand();
  if (command == nullptr) {
    return finish(144);
  }
  command->entity = entity;
  command->persistentId = world->persistent_id(entity);
  command->type = ComponentEditType::FoliagePatch;
  command->beforeExists = true;
  command->before = before;
  command->afterExists = true;
  command->after = after;

  engine::editor::CommandHistory history{};
  history.execute(command);

  FoliagePatchComponent removed{};
  if (!world->get_foliage_patch_component(entity, &removed) ||
      (removed.instanceCount != 1U) ||
      (removed.instances[0].offset.z != 2.0F) ||
      (removed.instances[0].scale != 0.75F)) {
    return finish(145);
  }

  history.undo();
  FoliagePatchComponent restored{};
  if (!world->get_foliage_patch_component(entity, &restored) ||
      (restored.instanceCount != 2U) ||
      (restored.instances[0].offset.x != 1.0F) ||
      (restored.instances[0].scale != 0.5F) ||
      (restored.instances[1].offset.z != 2.0F) ||
      (restored.instances[1].scale != 0.75F)) {
    return finish(146);
  }

  history.redo();
  FoliagePatchComponent redone{};
  if (!world->get_foliage_patch_component(entity, &redone) ||
      (redone.instanceCount != 1U) ||
      (redone.instances[0].offset.z != 2.0F)) {
    return finish(147);
  }

  return finish(0);
}

/// A primitive spawn command must attach its collider and rebuild the
/// convex-hull payload on every execute so redo restores physics.
int check_primitive_spawn_rebuilds_hull() noexcept {
  using engine::editor::EntityCreateCommand;
  using engine::runtime::Collider;
  using engine::runtime::Entity;
  using engine::runtime::World;

  std::unique_ptr<World> world(new (std::nothrow) World());
  if (world == nullptr) {
    return 150;
  }

  auto &session = engine::editor::editor_session();
  World *const previousWorld = session.world;
  session.world = world.get();
  const auto finish = [&session, previousWorld](int result) noexcept {
    session.world = previousWorld;
    return result;
  };

  auto *command = new (std::nothrow) EntityCreateCommand();
  if (command == nullptr) {
    return finish(151);
  }
  command->hasMesh = true;
  command->mesh.meshAssetId = 5ULL;
  command->hasCollider = true;
  engine::physics::ConvexHullData seededHull{};
  if (!engine::physics::build_cylinder_hull(&seededHull)) {
    return finish(158);
  }
  command->colliderComponent.shape = engine::math::ColliderShape::ConvexHull;
  command->colliderComponent.hullSource = engine::math::HullSource::Cylinder;
  command->colliderComponent.halfExtents = seededHull.localHalfExtents;

  engine::editor::CommandHistory history{};
  history.execute(command);

  const Entity spawned =
      world->find_entity_by_persistent_id(command->persistentId);
  if (spawned == engine::runtime::kInvalidEntity) {
    return finish(152);
  }
  Collider collider{};
  if (!world->get_collider(spawned, &collider) ||
      (collider.shape != engine::math::ColliderShape::ConvexHull)) {
    return finish(153);
  }
  const engine::physics::ConvexHullData *hull =
      engine::runtime::get_convex_hull_data(*world, spawned);
  if ((hull == nullptr) || (hull->vertexCount < 4U)) {
    return finish(154);
  }
  if ((collider.halfExtents.x != hull->localHalfExtents.x) ||
      (collider.halfExtents.y != hull->localHalfExtents.y) ||
      (collider.halfExtents.z != hull->localHalfExtents.z)) {
    return finish(155);
  }

  history.undo();
  if (world->alive_entity_count() != 0U) {
    return finish(156);
  }

  history.redo();
  const Entity redone =
      world->find_entity_by_persistent_id(command->persistentId);
  Collider redoneCollider{};
  if ((redone == engine::runtime::kInvalidEntity) ||
      !world->get_collider(redone, &redoneCollider) ||
      (redoneCollider.shape != engine::math::ColliderShape::ConvexHull) ||
      (engine::runtime::get_convex_hull_data(*world, redone) == nullptr)) {
    return finish(157);
  }

  return finish(0);
}

/// A parent cycle cannot be built any more: add_transform refuses the
/// closing link (#531), so the delete capture sees a plain parent/child
/// pair. The capture must still take exactly the true subtree and
/// round-trip through undo after the refused link.
int check_delete_capture_after_refused_parent_cycle() noexcept {
  using engine::editor::EntityDeleteCommand;
  using engine::runtime::Entity;
  using engine::runtime::Transform;
  using engine::runtime::World;

  std::unique_ptr<World> world(new (std::nothrow) World());
  if (world == nullptr) {
    return 170;
  }

  auto &session = engine::editor::editor_session();
  World *const previousWorld = session.world;
  session.world = world.get();
  const auto finish = [&session, previousWorld](int result) noexcept {
    session.world = previousWorld;
    return result;
  };

  const Entity a = world->create_scene_object();
  const Entity b = world->create_scene_object();
  if ((a == engine::runtime::kInvalidEntity) ||
      (b == engine::runtime::kInvalidEntity)) {
    return finish(171);
  }
  Transform linkA{};
  linkA.parentId = world->persistent_id(b);
  Transform linkB{};
  linkB.parentId = world->persistent_id(a);
  if (!world->add_transform(a, linkA) || world->add_transform(b, linkB)) {
    return finish(172); // the closing link must be refused
  }

  // Deleting the root b takes its child a with it; deleting a alone
  // leaves b.
  EntityDeleteCommand *const command =
      engine::editor::build_entity_delete_command(b);
  if ((command == nullptr) || (command->recordCount != 2U)) {
    delete command;
    return finish(173);
  }

  engine::editor::CommandHistory history{};
  history.execute(command);
  if (world->alive_entity_count() != 0U) {
    return finish(174);
  }

  history.undo();
  if (world->alive_entity_count() != 2U) {
    return finish(175);
  }

  EntityDeleteCommand *const leaf = engine::editor::build_entity_delete_command(
      world->find_entity_by_persistent_id(linkB.parentId));
  if ((leaf == nullptr) || (leaf->recordCount != 1U)) {
    delete leaf;
    return finish(176);
  }
  history.execute(leaf);
  if (world->alive_entity_count() != 1U) {
    return finish(177);
  }

  return finish(0);
}

/// A 1000+-deep parent chain must be captured iteratively (no stack
/// growth proportional to depth), deleted, and fully restored with its
/// parent links on undo.
int check_deep_chain_delete_round_trip() noexcept {
  using engine::editor::EntityDeleteCommand;
  using engine::runtime::Entity;
  using engine::runtime::Transform;
  using engine::runtime::World;

  constexpr std::size_t kChainLength = 1100U;

  std::unique_ptr<World> world(new (std::nothrow) World());
  if (world == nullptr) {
    return 180;
  }

  auto &session = engine::editor::editor_session();
  World *const previousWorld = session.world;
  session.world = world.get();
  const auto finish = [&session, previousWorld](int result) noexcept {
    session.world = previousWorld;
    return result;
  };

  Entity root = engine::runtime::kInvalidEntity;
  engine::runtime::PersistentId previousId =
      engine::runtime::kInvalidPersistentId;
  engine::runtime::PersistentId midParentId =
      engine::runtime::kInvalidPersistentId;
  engine::runtime::PersistentId midId = engine::runtime::kInvalidPersistentId;
  for (std::size_t i = 0U; i < kChainLength; ++i) {
    Transform transform{};
    transform.parentId = previousId;
    const Entity entity = world->create_scene_object(transform);
    if (entity == engine::runtime::kInvalidEntity) {
      return finish(181);
    }
    if (i == 0U) {
      root = entity;
    }
    if (i == (kChainLength / 2U)) {
      midParentId = previousId;
      midId = world->persistent_id(entity);
    }
    previousId = world->persistent_id(entity);
  }

  EntityDeleteCommand *const command =
      engine::editor::build_entity_delete_command(root);
  if ((command == nullptr) || (command->recordCount != kChainLength)) {
    delete command;
    return finish(182);
  }

  engine::editor::CommandHistory history{};
  history.execute(command);
  if (world->alive_entity_count() != 0U) {
    return finish(183);
  }

  history.undo();
  if (world->alive_entity_count() != kChainLength) {
    return finish(184);
  }
  const Entity restoredMid = world->find_entity_by_persistent_id(midId);
  Transform restoredLink{};
  if ((restoredMid == engine::runtime::kInvalidEntity) ||
      !world->get_transform(restoredMid, &restoredLink) ||
      (restoredLink.parentId != midParentId)) {
    return finish(185);
  }

  return finish(0);
}

/// Deleting a modest subtree in a world crowded with many unrelated
/// parented entities must capture exactly the subtree and leave every
/// unrelated entity untouched, then restore exactly that subtree on undo
/// (issue #86 L-01: collect_subtree_members switched from an O(subtree *
/// aliveCount) full-scan-per-member walk to a single sorted parentId
/// index, so this is the "many items" boundary that dimension needs).
int check_subtree_delete_scales_with_many_unrelated_entities() noexcept {
  using engine::editor::EntityDeleteCommand;
  using engine::runtime::Entity;
  using engine::runtime::PersistentId;
  using engine::runtime::Transform;
  using engine::runtime::World;

  constexpr std::size_t kUnrelatedPairCount = 4000U;
  constexpr std::size_t kSubtreeChildCount = 10U;
  constexpr std::size_t kSubtreeGrandchildrenPerChild = 3U;
  constexpr std::size_t kSubtreeMemberCount =
      1U + kSubtreeChildCount +
      (kSubtreeChildCount * kSubtreeGrandchildrenPerChild);

  std::unique_ptr<World> world(new (std::nothrow) World());
  if (world == nullptr) {
    return 200;
  }

  auto &session = engine::editor::editor_session();
  World *const previousWorld = session.world;
  session.world = world.get();
  const auto finish = [&session, previousWorld](int result) noexcept {
    session.world = previousWorld;
    return result;
  };

  // Interleave unrelated parent/child pairs with the target subtree's
  // creation so subtree members do not land at contiguous entity indices;
  // each pair gives the parentId index real width beyond the subtree.
  const auto spawn_unrelated_pair = [&world]() noexcept -> bool {
    const Entity parent = world->create_scene_object(Transform{});
    if (parent == engine::runtime::kInvalidEntity) {
      return false;
    }
    Transform childTransform{};
    childTransform.parentId = world->persistent_id(parent);
    return world->create_scene_object(childTransform) !=
          engine::runtime::kInvalidEntity;
  };

  for (std::size_t i = 0U; i < (kUnrelatedPairCount / 2U); ++i) {
    if (!spawn_unrelated_pair()) {
      return finish(201);
    }
  }

  const Entity root = world->create_scene_object(Transform{});
  if (root == engine::runtime::kInvalidEntity) {
    return finish(202);
  }
  const PersistentId rootId = world->persistent_id(root);
  PersistentId firstChildId = engine::runtime::kInvalidPersistentId;
  for (std::size_t c = 0U; c < kSubtreeChildCount; ++c) {
    Transform childTransform{};
    childTransform.parentId = rootId;
    const Entity child = world->create_scene_object(childTransform);
    if (child == engine::runtime::kInvalidEntity) {
      return finish(203);
    }
    const PersistentId childId = world->persistent_id(child);
    if (c == 0U) {
      firstChildId = childId;
    }
    for (std::size_t g = 0U; g < kSubtreeGrandchildrenPerChild; ++g) {
      Transform grandchildTransform{};
      grandchildTransform.parentId = childId;
      if (world->create_scene_object(grandchildTransform) ==
          engine::runtime::kInvalidEntity) {
        return finish(204);
      }
    }
    // Scatter more unrelated pairs between subtree siblings.
    if (!spawn_unrelated_pair()) {
      return finish(205);
    }
  }

  for (std::size_t i = 0U; i < (kUnrelatedPairCount / 2U); ++i) {
    if (!spawn_unrelated_pair()) {
      return finish(206);
    }
  }

  const std::size_t aliveBeforeDelete = world->alive_entity_count();
  const std::size_t expectedUnrelated =
      aliveBeforeDelete - kSubtreeMemberCount;

  EntityDeleteCommand *const command =
      engine::editor::build_entity_delete_command(root);
  if ((command == nullptr) ||
      (command->recordCount != kSubtreeMemberCount)) {
    delete command;
    return finish(207);
  }

  engine::editor::CommandHistory history{};
  history.execute(command);
  if (world->alive_entity_count() != expectedUnrelated) {
    return finish(208);
  }
  if (world->find_entity_by_persistent_id(rootId) !=
      engine::runtime::kInvalidEntity) {
    return finish(209);
  }

  history.undo();
  if (world->alive_entity_count() != aliveBeforeDelete) {
    return finish(210);
  }
  const Entity restoredFirstChild =
      world->find_entity_by_persistent_id(firstChildId);
  Transform restoredLink{};
  if ((restoredFirstChild == engine::runtime::kInvalidEntity) ||
      !world->get_transform(restoredFirstChild, &restoredLink) ||
      (restoredLink.parentId != rootId)) {
    return finish(211);
  }

  return finish(0);
}

/// Reparenting an entity under its own descendant must be refused at any
/// depth (the historical guard walked at most 256 ancestors and then
/// allowed the cycle).
int check_reparent_refuses_deep_descendant() noexcept {
  using engine::runtime::Entity;
  using engine::runtime::Transform;
  using engine::runtime::World;

  constexpr std::size_t kChainLength = 300U;

  std::unique_ptr<World> world(new (std::nothrow) World());
  if (world == nullptr) {
    return 190;
  }

  auto &session = engine::editor::editor_session();
  World *const previousWorld = session.world;
  session.world = world.get();
  const auto finish = [&session, previousWorld](int result) noexcept {
    session.commandHistory.clear();
    session.world = previousWorld;
    return result;
  };

  Entity root = engine::runtime::kInvalidEntity;
  Entity deepest = engine::runtime::kInvalidEntity;
  engine::runtime::PersistentId previousId =
      engine::runtime::kInvalidPersistentId;
  for (std::size_t i = 0U; i < kChainLength; ++i) {
    Transform transform{};
    transform.parentId = previousId;
    const Entity entity = world->create_scene_object(transform);
    if (entity == engine::runtime::kInvalidEntity) {
      return finish(191);
    }
    if (i == 0U) {
      root = entity;
    }
    deepest = entity;
    previousId = world->persistent_id(entity);
  }

  if (engine::editor::execute_reparent(root, deepest)) {
    return finish(192);
  }
  Transform rootLink{};
  if (!world->get_transform(root, &rootLink) ||
      (rootLink.parentId != engine::runtime::kInvalidPersistentId)) {
    return finish(193);
  }

  if (!engine::editor::execute_reparent(deepest, root)) {
    return finish(194);
  }
  Transform deepestLink{};
  if (!world->get_transform(deepest, &deepestLink) ||
      (deepestLink.parentId != world->persistent_id(root))) {
    return finish(195);
  }

  return finish(0);
}

int g_reparentWarnings = 0;

void count_reparent_warning(engine::core::LogLevel level, const char *channel,
                            const char *message, void * /*userData*/) noexcept {
  if ((level == engine::core::LogLevel::Warning) && (channel != nullptr) &&
      (std::strcmp(channel, "editor") == 0) && (message != nullptr) &&
      (std::strstr(message, "reparent") != nullptr)) {
    ++g_reparentWarnings;
  }
}

/// Largest difference between two world matrices' entries.
float matrix_deviation(const engine::math::Mat4 &a,
                       const engine::math::Mat4 &b) noexcept {
  float deviation = 0.0F;
  for (int c = 0; c < 4; ++c) {
    deviation =
        std::fmax(deviation, std::fabs(a.columns[c].x - b.columns[c].x));
    deviation =
        std::fmax(deviation, std::fabs(a.columns[c].y - b.columns[c].y));
    deviation =
        std::fmax(deviation, std::fabs(a.columns[c].z - b.columns[c].z));
    deviation =
        std::fmax(deviation, std::fabs(a.columns[c].w - b.columns[c].w));
  }
  return deviation;
}

bool same_local(const engine::runtime::Transform &a,
                const engine::runtime::Transform &b) noexcept {
  return (a.parentId == b.parentId) &&
         (std::memcmp(&a.position, &b.position, sizeof(a.position)) == 0) &&
         (std::memcmp(&a.rotation, &b.rotation, sizeof(a.rotation)) == 0) &&
         (std::memcmp(&a.scale, &b.scale, sizeof(a.scale)) == 0);
}

/// Reparenting by drag keeps the child where it is in the world, as
/// Unity's SetParent, Godot's reparent and Unreal's attach do: under a
/// translated, rotated and scaled parent, mirrored or not, and back to the
/// root the child's world matrix holds, and undo and redo restore the exact
/// local transforms. A parent whose non-uniform scale shears the child keeps
/// the child's position and warns; a zero-scale parent is refused.
int check_reparent_keeps_world_pose() noexcept {
  using engine::math::Vec3;
  using engine::runtime::Entity;
  using engine::runtime::Transform;
  using engine::runtime::World;

  std::unique_ptr<World> world(new (std::nothrow) World());
  if ((world == nullptr) || !engine::core::initialize_logging() ||
      !engine::core::log_register_sink(&count_reparent_warning, nullptr)) {
    return 200;
  }
  auto &session = engine::editor::editor_session();
  World *const previousWorld = session.world;
  session.world = world.get();
  const auto finish = [&session, previousWorld](int result) noexcept {
    session.commandHistory.clear();
    session.world = previousWorld;
    engine::core::log_unregister_sink(&count_reparent_warning, nullptr);
    engine::core::shutdown_logging();
    return result;
  };
  // float32 round-off of an inverse, a product and a decomposition on
  // entries up to about 20: a few dozen ulps (an ulp at 16 is 1.9e-6).
  constexpr float kTolerance = 1.0e-4F;

  Transform parentLocal{};
  parentLocal.position = Vec3(10.0F, 0.0F, -4.0F);
  parentLocal.rotation =
      engine::math::from_axis_angle(Vec3(0.0F, 1.0F, 0.0F), 1.5707964F);
  parentLocal.scale = Vec3(2.0F, 2.0F, 2.0F);
  Transform childLocal{};
  childLocal.position = Vec3(1.0F, 2.0F, 3.0F);
  childLocal.rotation =
      engine::math::from_axis_angle(Vec3(1.0F, 0.0F, 0.0F), 0.5235988F);
  childLocal.scale = Vec3(1.0F, 0.5F, 1.0F);
  const Entity parent = world->create_scene_object(parentLocal);
  const Entity child = world->create_scene_object(childLocal);
  engine::physics::PhysicsTransform before{};
  if ((parent == engine::runtime::kInvalidEntity) ||
      (child == engine::runtime::kInvalidEntity) ||
      !world->get_physics_transform(child, &before)) {
    return finish(201);
  }

  engine::physics::PhysicsTransform under{};
  Transform parented{};
  if (!engine::editor::execute_reparent(child, parent) ||
      !world->get_physics_transform(child, &under) ||
      !world->get_transform(child, &parented) ||
      (parented.parentId != world->persistent_id(parent))) {
    return finish(202);
  }
  if (matrix_deviation(before.matrix, under.matrix) > kTolerance) {
    return finish(203); // the child moved in the world
  }

  Transform undone{};
  Transform redone{};
  if (!session.commandHistory.undo() || !world->get_transform(child, &undone) ||
      !same_local(undone, childLocal) || !session.commandHistory.redo() ||
      !world->get_transform(child, &redone) || !same_local(redone, parented)) {
    return finish(204);
  }

  engine::physics::PhysicsTransform rooted{};
  Transform unparented{};
  if (!engine::editor::execute_reparent(child,
                                        engine::runtime::kInvalidEntity) ||
      !world->get_physics_transform(child, &rooted) ||
      !world->get_transform(child, &unparented) ||
      (unparented.parentId != engine::runtime::kInvalidPersistentId) ||
      (matrix_deviation(before.matrix, rooted.matrix) > kTolerance)) {
    return finish(205);
  }
  if (g_reparentWarnings != 0) {
    return finish(206); // a uniform parent needs no warning
  }

  // Nor does one that is as large along each axis but mirrored (#1690).
  for (unsigned axes = 1U; axes < 8U; ++axes) {
    Transform mirrored = parentLocal;
    mirrored.scale = Vec3(((axes & 1U) != 0U) ? -2.0F : 2.0F,
                          ((axes & 2U) != 0U) ? -2.0F : 2.0F,
                          ((axes & 4U) != 0U) ? -2.0F : 2.0F);
    engine::physics::PhysicsTransform inside{};
    engine::physics::PhysicsTransform outside{};
    if (!world->add_transform(parent, mirrored) ||
        !engine::editor::execute_reparent(child, parent) ||
        !world->get_physics_transform(child, &inside) ||
        !engine::editor::execute_reparent(child,
                                          engine::runtime::kInvalidEntity) ||
        !world->get_physics_transform(child, &outside) ||
        (matrix_deviation(before.matrix, inside.matrix) > kTolerance) ||
        (matrix_deviation(before.matrix, outside.matrix) > kTolerance) ||
        (g_reparentWarnings != 0)) {
      return finish(219);
    }
  }

  // A rotated parent with a non-uniform scale shears a rotated child.
  Transform stretched{};
  stretched.rotation =
      engine::math::from_axis_angle(Vec3(0.0F, 0.0F, 1.0F), 0.7853982F);
  stretched.scale = Vec3(1.0F, 3.0F, 1.0F);
  const Entity stretchParent = world->create_scene_object(stretched);
  engine::physics::PhysicsTransform sheared{};
  if ((stretchParent == engine::runtime::kInvalidEntity) ||
      !engine::editor::execute_reparent(child, stretchParent) ||
      !world->get_physics_transform(child, &sheared)) {
    return finish(207);
  }
  const Vec3 kept(sheared.matrix.columns[3].x, sheared.matrix.columns[3].y,
                  sheared.matrix.columns[3].z);
  if ((g_reparentWarnings != 1) ||
      (std::fabs(kept.x - before.matrix.columns[3].x) > kTolerance) ||
      (std::fabs(kept.y - before.matrix.columns[3].y) > kTolerance) ||
      (std::fabs(kept.z - before.matrix.columns[3].z) > kTolerance)) {
    return finish(208);
  }

  // A zero scale cannot be inverted: refused, the child untouched.
  Transform flat{};
  flat.scale = Vec3(0.0F, 1.0F, 1.0F);
  const Entity flatParent = world->create_scene_object(flat);
  Transform beforeRefusal{};
  Transform afterRefusal{};
  if ((flatParent == engine::runtime::kInvalidEntity) ||
      !world->get_transform(child, &beforeRefusal) ||
      engine::editor::execute_reparent(child, flatParent) ||
      !world->get_transform(child, &afterRefusal) ||
      !same_local(beforeRefusal, afterRefusal)) {
    return finish(209);
  }
  return finish(0);
}

/// The primitive spawn helper must produce a named scene object resting
/// on the ground with the builtin mesh id, undoable through the session
/// history.
int check_execute_primitive_spawn_names_and_meshes() noexcept {
  using engine::runtime::Entity;
  using engine::runtime::MeshComponent;
  using engine::runtime::NameComponent;
  using engine::runtime::Transform;
  using engine::runtime::World;

  std::unique_ptr<World> world(new (std::nothrow) World());
  if (world == nullptr) {
    return 160;
  }

  auto &session = engine::editor::editor_session();
  World *const previousWorld = session.world;
  session.world = world.get();
  const auto finish = [&session, previousWorld](int result) noexcept {
    session.commandHistory.clear();
    session.world = previousWorld;
    return result;
  };

  const Entity cube = engine::editor::execute_primitive_spawn(
      engine::editor::EditorPrimitive::Cube);
  if (cube == engine::runtime::kInvalidEntity) {
    return finish(161);
  }

  NameComponent cubeName{};
  MeshComponent cubeMesh{};
  Transform cubeTransform{};
  if (!world->get_name_component(cube, &cubeName) ||
      (std::strcmp(cubeName.name, "Cube") != 0) ||
      !world->get_mesh_component(cube, &cubeMesh) ||
      (cubeMesh.meshAssetId !=
       engine::content::make_asset_id_from_path("builtin://cube")) ||
      !world->get_transform(cube, &cubeTransform) ||
      (cubeTransform.position.y != 0.5F)) {
    return finish(162);
  }

  session.commandHistory.undo();
  if (world->alive_entity_count() != 0U) {
    return finish(163);
  }

  // #651: a plane placed on the ground records y = +0. Negative zero
  // compares equal but is a different bit pattern, so a plane placed from
  // the menu and one typed to the same position hashed differently.
  const Entity plane = engine::editor::execute_primitive_spawn(
      engine::editor::EditorPrimitive::Plane);
  Transform planeTransform{};
  if ((plane == engine::runtime::kInvalidEntity) ||
      !world->get_transform(plane, &planeTransform)) {
    return finish(164);
  }
  if (std::signbit(planeTransform.position.x) ||
      std::signbit(planeTransform.position.y) ||
      std::signbit(planeTransform.position.z)) {
    std::fprintf(stderr, "the plane spawned at a negative zero\n");
    return finish(165);
  }

  return finish(0);
}

} // namespace

static_assert(!std::is_copy_constructible_v<engine::editor::CommandHistory>);
static_assert(!std::is_copy_assignable_v<engine::editor::CommandHistory>);
static_assert(!std::is_move_constructible_v<engine::editor::CommandHistory>);
static_assert(!std::is_move_assignable_v<engine::editor::CommandHistory>);

int main() {
  int result = check_parented_gizmo_world_to_local_conversion();
  if (result != 0) {
    std::fprintf(stderr, "command_history_test failed: %d\n", result);
    return result;
  }

  result = check_destructor_releases_commands();
  if (result != 0) {
    std::fprintf(stderr, "command_history_test failed: %d\n", result);
    return result;
  }

  result = check_redo_entries_are_released();
  if (result != 0) {
    std::fprintf(stderr, "command_history_test failed: %d\n", result);
    return result;
  }

  result = check_reparent_keeps_world_pose();
  if (result != 0) {
    std::fprintf(stderr, "command_history_test failed: %d\n", result);
    return result;
  }

  result = check_history_holds_past_the_old_cap();
  if (result != 0) {
    return result;
  }
  result = check_budget_eviction_releases_oldest_command();
  if (result != 0) {
    std::fprintf(stderr, "command_history_test failed: %d\n", result);
    return result;
  }

  result = check_undo_redo_dispatch();
  if (result != 0) {
    std::fprintf(stderr, "command_history_test failed: %d\n", result);
    return result;
  }

  result = check_component_command_rejects_recycled_entity();
  if (result != 0) {
    std::fprintf(stderr, "command_history_test failed: %d\n", result);
    return result;
  }

  result = check_commands_resolve_persistent_id_after_recreate();
  if (result != 0) {
    std::fprintf(stderr, "command_history_test failed: %d\n", result);
    return result;
  }

  result = check_reparent_resolves_persistent_id_after_recreate();
  if (result != 0) {
    std::fprintf(stderr, "command_history_test failed: %d\n", result);
    return result;
  }

  result = check_entity_create_undo_redo();
  if (result != 0) {
    std::fprintf(stderr, "command_history_test failed: %d\n", result);
    return result;
  }

  result = check_entity_delete_restores_subtree();
  if (result != 0) {
    std::fprintf(stderr, "command_history_test failed: %d\n", result);
    return result;
  }

  result = check_entity_create_with_mesh_payload();
  if (result != 0) {
    std::fprintf(stderr, "command_history_test failed: %d\n", result);
    return result;
  }

  result = check_create_edit_chain_survives_undo_redo();
  if (result != 0) {
    std::fprintf(stderr, "command_history_test failed: %d\n", result);
    return result;
  }

  result = check_foliage_instance_edit_round_trip();
  if (result != 0) {
    std::fprintf(stderr, "command_history_test failed: %d\n", result);
    return result;
  }

  result = check_primitive_spawn_rebuilds_hull();
  if (result != 0) {
    std::fprintf(stderr, "command_history_test failed: %d\n", result);
    return result;
  }

  result = check_execute_primitive_spawn_names_and_meshes();
  if (result != 0) {
    std::fprintf(stderr, "command_history_test failed: %d\n", result);
    return result;
  }

  result = check_delete_capture_after_refused_parent_cycle();
  if (result != 0) {
    std::fprintf(stderr, "command_history_test failed: %d\n", result);
    return result;
  }

  result = check_deep_chain_delete_round_trip();
  if (result != 0) {
    std::fprintf(stderr, "command_history_test failed: %d\n", result);
    return result;
  }

  result = check_reparent_refuses_deep_descendant();
  if (result != 0) {
    std::fprintf(stderr, "command_history_test failed: %d\n", result);
    return result;
  }

  result = check_subtree_delete_scales_with_many_unrelated_entities();
  if (result != 0) {
    std::fprintf(stderr, "command_history_test failed: %d\n", result);
    return result;
  }

  std::printf("command_history_test: all tests passed\n");
  return 0;
}
