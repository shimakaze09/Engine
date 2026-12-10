// Implements the editor's record of an agent's scene edits, declared in
// editor_agent_edits.h.

#include "editor_agent_edits.h"

#include <utility>

#include "editor_component_registry.h"
#include "editor_session.h"
#include "engine/core/logging.h"
#include "engine/runtime/world.h"

namespace engine::editor {

namespace {

/// The edit begun and not yet ended.
std::unique_ptr<AgentEditCommand> g_pending{};

/// Captures the subtree `id` roots into `records`; an id naming nothing
/// alive captures nothing. False on allocation failure.
bool capture(runtime::World &world, core::PersistentId id,
             std::unique_ptr<EntityDeleteRecord[]> *records,
             std::size_t *count) noexcept {
  records->reset();
  *count = 0U;
  const runtime::Entity root = (id != core::kInvalidPersistentId)
                                   ? world.find_entity_by_persistent_id(id)
                                   : runtime::kInvalidEntity;
  if (root == runtime::kInvalidEntity) {
    return true;
  }
  std::unique_ptr<EntityDeleteCommand> subtree(
      build_entity_delete_command(root));
  if (subtree == nullptr) {
    return false;
  }
  *records = std::move(subtree->records);
  *count = subtree->recordCount;
  return true;
}

bool holds(const EntityDeleteRecord *records, std::size_t count,
           core::PersistentId id) noexcept {
  for (std::size_t i = 0U; i < count; ++i) {
    if (records[i].persistentId == id) {
      return true;
    }
  }
  return false;
}

/// Sets `entity`'s components to `record`'s: each recorded one added or
/// replaced, each other one it carries removed.
bool apply_record(runtime::Entity entity,
                  const EntityDeleteRecord &record) noexcept {
  for (std::size_t typeIndex = 0U; typeIndex < kComponentEditTypeCount;
       ++typeIndex) {
    const auto type = static_cast<ComponentEditType>(typeIndex);
    const bool present = record.present[typeIndex];
    if ((present || has_component_of_type(type, entity)) &&
        !apply_component_snapshot(type, entity, present, record.components)) {
      return false;
    }
  }
  return true;
}

/// Moves the World from the `from` records to the `to` records.
bool move_to(runtime::World &world, const EntityDeleteRecord *from,
             std::size_t fromCount, const EntityDeleteRecord *to,
             std::size_t toCount) noexcept {
  // Children before parents: destroying a parent takes its subtree.
  for (std::size_t i = fromCount; i > 0U; --i) {
    const EntityDeleteRecord &record = from[i - 1U];
    const runtime::Entity member =
        world.find_entity_by_persistent_id(record.persistentId);
    if (!holds(to, toCount, record.persistentId) &&
        (member != runtime::kInvalidEntity) && !world.destroy_entity(member)) {
      return false;
    }
  }
  constexpr std::size_t transformSlot =
      static_cast<std::size_t>(ComponentEditType::Transform);
  for (std::size_t i = 0U; i < toCount; ++i) {
    const EntityDeleteRecord &record = to[i];
    runtime::Entity member =
        world.find_entity_by_persistent_id(record.persistentId);
    if (member == runtime::kInvalidEntity) {
      member = record.present[transformSlot]
                   ? world.create_scene_object_with_persistent_id(
                         record.persistentId, record.components.transform)
                   : world.create_entity_with_persistent_id(
                         record.persistentId);
    }
    if ((member == runtime::kInvalidEntity) || !apply_record(member, record)) {
      return false;
    }
  }
  return true;
}

/// move_to, putting back what it changed when it cannot finish.
bool step(const EntityDeleteRecord *from, std::size_t fromCount,
          const EntityDeleteRecord *to, std::size_t toCount) noexcept {
  runtime::World *world = editor_session().world;
  if (world == nullptr) {
    return false;
  }
  if (move_to(*world, from, fromCount, to, toCount)) {
    return true;
  }
  static_cast<void>(move_to(*world, to, toCount, from, fromCount));
  return false;
}

} // namespace

bool AgentEditCommand::execute() noexcept {
  return step(before.get(), beforeCount, after.get(), afterCount);
}

bool AgentEditCommand::undo() noexcept {
  return step(after.get(), afterCount, before.get(), beforeCount);
}

bool begin_agent_edit(core::PersistentId persistentId) noexcept {
  g_pending.reset();
  runtime::World *world = editor_session().world;
  if ((world == nullptr) || !world_is_editable()) {
    return false;
  }
  // An Inspector edit in progress lands first, as its own step.
  inspector_commit_pending_edit();
  g_pending.reset(allocate_command<AgentEditCommand>());
  if ((g_pending == nullptr) ||
      !capture(*world, persistentId, &g_pending->before,
               &g_pending->beforeCount)) {
    g_pending.reset();
    core::log_message(core::LogLevel::Warning, "editor",
                      "an agent's edit could not be recorded for undo (out "
                      "of memory); it applies without an undo step");
    return false;
  }
  return true;
}

void end_agent_edit(core::PersistentId persistentId, bool applied) noexcept {
  std::unique_ptr<AgentEditCommand> command = std::move(g_pending);
  runtime::World *world = editor_session().world;
  if ((command == nullptr) || !applied || (world == nullptr)) {
    return;
  }
  if (!capture(*world, persistentId, &command->after, &command->afterCount)) {
    // The edit stands, so the scene must still read as changed.
    editor_session().document.unrecordedEdit = true;
    core::log_message(core::LogLevel::Warning, "editor",
                      "an agent's edit could not be recorded for undo (out "
                      "of memory); it stands without an undo step");
    return;
  }
  // The World already holds the after state, so execute() only confirms
  // it; the history takes the command as one step. Refused, the edit still
  // stands, so the scene must still read as changed.
  if (!editor_session().commandHistory.execute(command.release())) {
    editor_session().document.unrecordedEdit = true;
  }
}

} // namespace engine::editor
