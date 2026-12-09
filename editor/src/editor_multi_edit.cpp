// Implements multi-entity Inspector support declared in editor_multi_edit.h.

#include "editor_multi_edit.h"

#if defined(__clang__) && (defined(__x86_64__) || defined(__i386__)) &&        \
    !defined(__PRFCHWINTRIN_H)
#define __PRFCHWINTRIN_H // NOLINT(bugprone-reserved-identifier)
#endif

#include "imgui.h"

#include <array>
#include <cstddef>
#include <cstring>
#include <new>

#include "editor_commands.h"
#include "editor_inspector_metadata.h"
#include "editor_session.h"
#include "engine/core/logging.h"
#include "engine/core/nothrow_buffer.h"
#include "engine/core/reflect.h"
#include "engine/runtime/world.h"

namespace engine::editor {

void *component_member_ptr(ComponentEditType type,
                           ComponentEditSnapshot *snapshot) noexcept {
  if (snapshot == nullptr) {
    return nullptr;
  }
  switch (type) {
#define ENGINE_ICR_PTR_ROW(Type, Key, GetFn, AddFn, RemoveFn)                 \
  case ComponentEditType::ENGINE_ICR_ALIAS(Type):                             \
    return &snapshot->ENGINE_ICR_MEMBER(Type);
    ENGINE_PERSISTENT_COMPONENT_TABLE(ENGINE_ICR_PTR_ROW)
#undef ENGINE_ICR_PTR_ROW
  }
  return nullptr;
}

const void *
component_member_ptr(ComponentEditType type,
                     const ComponentEditSnapshot &snapshot) noexcept {
  return component_member_ptr(type, const_cast<ComponentEditSnapshot *>(&snapshot));
}

void compute_selection_common_components(
    std::array<bool, kComponentEditTypeCount> *outCommon) noexcept {
  if (outCommon == nullptr) {
    return;
  }
  outCommon->fill(false);
  const EditorSession &session = editor_session();
  if ((session.world == nullptr) || (session.selectedEntityCount == 0U)) {
    return;
  }
  for (std::size_t t = 0U; t < kComponentEditTypeCount; ++t) {
    const auto type = static_cast<ComponentEditType>(t);
    bool all = true;
    for (std::size_t i = 0U; all && (i < session.selectedEntityCount); ++i) {
      all = has_component_of_type(type, session.selectedEntities[i]);
    }
    (*outCommon)[t] = all;
  }
}

bool selection_field_is_mixed(ComponentEditType type, std::size_t fieldOffset,
                              std::size_t fieldSize) noexcept {
  const EditorSession &session = editor_session();
  if ((session.world == nullptr) || (session.selectedEntityCount < 2U)) {
    return false;
  }
  ComponentEditSnapshot first{};
  if (!capture_component_snapshot(type, session.selectedEntities[0], &first)) {
    return false;
  }
  const void *firstMember = component_member_ptr(type, first);
  if (firstMember == nullptr) {
    return false;
  }
  const auto *firstBytes = static_cast<const std::byte *>(firstMember);

  for (std::size_t i = 1U; i < session.selectedEntityCount; ++i) {
    ComponentEditSnapshot other{};
    if (!capture_component_snapshot(type, session.selectedEntities[i],
                                    &other)) {
      // Presence is guaranteed by compute_selection_common_components
      // before this is called for a drawn section; treat an unexpected
      // miss as mixed rather than silently reporting "common".
      return true;
    }
    const void *otherMember = component_member_ptr(type, other);
    if (otherMember == nullptr) {
      return true;
    }
    if (std::memcmp(static_cast<const void *>(firstBytes + fieldOffset),
                    static_cast<const std::byte *>(otherMember) + fieldOffset,
                    fieldSize) != 0) {
      return true;
    }
  }
  return false;
}

bool selection_representative_component(
    ComponentEditType type, ComponentEditSnapshot *outRepresentative) noexcept {
  const EditorSession &session = editor_session();
  if ((session.world == nullptr) || (session.selectedEntityCount == 0U) ||
      (outRepresentative == nullptr)) {
    return false;
  }
  return capture_component_snapshot(type, session.selectedEntities[0],
                                    outRepresentative);
}

namespace {

/// One entity's before/after component value inside a multi-edit gesture.
/// beforeExists/afterExists default true (a value-only field edit never
/// changes presence); apply_multi_component_remove sets afterExists false
/// so the same command shape and atomic rollback cover batch removal too.
struct MultiEditEntry final {
  runtime::Entity entity{};
  runtime::PersistentId persistentId = runtime::kInvalidPersistentId;
  ComponentEditSnapshot before{};
  ComponentEditSnapshot after{};
  bool beforeExists = true;
  bool afterExists = true;
};

/// Undoable batch edit: applies one component type's before/after snapshot
/// to every captured entity as a single history entry (one gesture, one
/// undo step). execute()/undo() are atomic -- a mid-batch failure rolls
/// back everything already touched this call and reports failure instead
/// of leaving a partially-applied selection.
struct MultiComponentEditCommand final : EditorCommand {
  ComponentEditType type = ComponentEditType::Transform;
  /// Sized to the selection the command was built from.
  core::NothrowBuffer<MultiEditEntry> entries{};
  std::size_t entryCount = 0U;

  bool execute() noexcept override { return apply_all(true); }
  bool undo() noexcept override { return apply_all(false); }
  std::size_t memory_bytes() const noexcept override {
    return sizeof(*this) + (entries.size() * sizeof(MultiEditEntry));
  }

private:
  bool apply_all(bool useAfter) noexcept {
    std::size_t applied = 0U;
    bool ok = true;
    for (; applied < entryCount; ++applied) {
      MultiEditEntry &entry = entries[applied];
      const runtime::Entity target =
          resolve_command_target(entry.entity, entry.persistentId);
      const ComponentEditSnapshot &snapshot =
          useAfter ? entry.after : entry.before;
      const bool exists = useAfter ? entry.afterExists : entry.beforeExists;
      if (!apply_component_snapshot(type, target, exists, snapshot)) {
        ok = false;
        break;
      }
    }
    if (ok) {
      return true;
    }
    // Roll every already-applied entry back to the endpoint this call
    // started from, so a mid-batch failure leaves the world exactly as it
    // found it rather than half-migrated.
    for (std::size_t i = 0U; i < applied; ++i) {
      MultiEditEntry &entry = entries[i];
      const runtime::Entity target =
          resolve_command_target(entry.entity, entry.persistentId);
      const ComponentEditSnapshot &rollback =
          useAfter ? entry.before : entry.after;
      const bool rollbackExists =
          useAfter ? entry.beforeExists : entry.afterExists;
      static_cast<void>(
          apply_component_snapshot(type, target, rollbackExists, rollback));
    }
    return false;
  }
};

/// Open multi-selection drag: the field, the selection it started on, and
/// every member's pre-gesture component (the undo endpoint).
struct MultiEditGesture final {
  bool active = false;
  ComponentEditType type = ComponentEditType::Transform;
  std::size_t fieldOffset = 0U;
  std::size_t fieldSize = 0U;
  /// Sized to the selection the gesture opened on.
  core::NothrowBuffer<MultiEditEntry> entries{};
  std::size_t entryCount = 0U;
};

/// Process-wide multi-edit gesture behind multi_edit_stage_field.
MultiEditGesture g_multiGesture{};

/// True when the gesture was opened on exactly the current selection.
bool gesture_matches_selection(const MultiEditGesture &gesture,
                               const EditorSession &session) noexcept {
  if (gesture.entryCount != session.selectedEntityCount) {
    return false;
  }
  for (std::size_t i = 0U; i < gesture.entryCount; ++i) {
    if (gesture.entries[i].entity != session.selectedEntities[i]) {
      return false;
    }
  }
  return true;
}

} // namespace

bool multi_edit_stage_field(ComponentEditType type, std::size_t fieldOffset,
                            std::size_t fieldSize,
                            const ComponentEditSnapshot &fieldSource) noexcept {
  EditorSession &session = editor_session();
  runtime::World *const world = session.world;
  if ((world == nullptr) || (session.selectedEntityCount == 0U)) {
    return false;
  }
  const void *sourceMember = component_member_ptr(type, fieldSource);
  if (sourceMember == nullptr) {
    return false;
  }
  const auto *sourceBytes =
      static_cast<const std::byte *>(sourceMember) + fieldOffset;

  MultiEditGesture &gesture = g_multiGesture;
  if (gesture.active &&
      ((gesture.type != type) || (gesture.fieldOffset != fieldOffset) ||
       (gesture.fieldSize != fieldSize) ||
       !gesture_matches_selection(gesture, session))) {
    multi_edit_commit_gesture();
  }
  if (!gesture.active) {
    // Open on the whole selection or not at all: an entity that cannot
    // be captured has no undo endpoint, and neither does one the buffer
    // could not be sized for.
    if (!gesture.entries.allocate(session.selectedEntityCount)) {
      core::log_message(core::LogLevel::Error, "editor",
                        "multi-edit could not start: out of memory for the "
                        "selection's undo record");
      return false;
    }
    std::size_t captured = 0U;
    for (; captured < session.selectedEntityCount; ++captured) {
      MultiEditEntry &entry = gesture.entries[captured];
      const runtime::Entity entity = session.selectedEntities[captured];
      if (!world->is_alive(entity) ||
          !capture_component_snapshot(type, entity, &entry.before)) {
        return false;
      }
      entry.entity = entity;
      entry.persistentId = world->persistent_id(entity);
      entry.beforeExists = true;
      entry.afterExists = true;
    }
    gesture.active = true;
    gesture.type = type;
    gesture.fieldOffset = fieldOffset;
    gesture.fieldSize = fieldSize;
    gesture.entryCount = captured;
    inspector_commit_pending_edit();
  }

  // This frame's value lands on every member or on none: each member's
  // current value is parked in `after` so a refused write can roll the
  // members already touched back to it.
  std::size_t applied = 0U;
  bool ok = true;
  for (; applied < gesture.entryCount; ++applied) {
    MultiEditEntry &entry = gesture.entries[applied];
    if (!world->is_alive(entry.entity) ||
        !capture_component_snapshot(type, entry.entity, &entry.after)) {
      ok = false;
      break;
    }
    ComponentEditSnapshot staged = entry.after;
    void *stagedMember = component_member_ptr(type, &staged);
    if (stagedMember == nullptr) {
      ok = false;
      break;
    }
    std::memcpy(static_cast<std::byte *>(stagedMember) + fieldOffset,
                sourceBytes, fieldSize);
    if (!apply_component_snapshot(type, entry.entity, true, staged)) {
      ok = false;
      break;
    }
  }
  if (ok) {
    return true;
  }
  for (std::size_t i = 0U; i < applied; ++i) {
    MultiEditEntry &entry = gesture.entries[i];
    static_cast<void>(
        apply_component_snapshot(type, entry.entity, true, entry.after));
  }
  return false;
}

void multi_edit_commit_gesture() noexcept {
  MultiEditGesture &gesture = g_multiGesture;
  if (!gesture.active) {
    return;
  }
  gesture.active = false;
  EditorSession &session = editor_session();
  runtime::World *const world = session.world;
  if (world == nullptr) {
    return;
  }

  auto *cmd = new (std::nothrow) MultiComponentEditCommand();
  if (cmd == nullptr) {
    // The drag already reached the world frame by frame; without a
    // command the history cannot account for it, so the document tracks
    // it as dirty by hand and says so.
    core::log_message(core::LogLevel::Error, "editor",
                      "multi-edit gesture could not be recorded: out of "
                      "memory; the edit stays applied but is not undoable");
    session.document.unrecordedEdit = true;
    return;
  }
  cmd->type = gesture.type;
  if (!cmd->entries.allocate(gesture.entryCount)) {
    delete cmd;
    core::log_message(core::LogLevel::Error, "editor",
                      "multi-edit gesture could not be recorded: out of "
                      "memory; the edit stays applied but is not undoable");
    session.document.unrecordedEdit = true;
    return;
  }
  bool changed = false;
  for (std::size_t i = 0U; i < gesture.entryCount; ++i) {
    MultiEditEntry entry = gesture.entries[i];
    // A member destroyed mid-drag has nothing left to restore.
    if (!world->is_alive(entry.entity) ||
        !capture_component_snapshot(gesture.type, entry.entity,
                                    &entry.after)) {
      continue;
    }
    if (std::memcmp(&entry.before, &entry.after, sizeof(entry.before)) != 0) {
      changed = true;
    }
    cmd->entries[cmd->entryCount++] = entry;
  }
  if (!changed) {
    delete cmd;
    return;
  }
  inspector_commit_pending_edit();
  // execute re-applies the values the drag already wrote; a refused
  // record leaves the applied drag as an unrecorded edit.
  if (!session.commandHistory.execute(cmd)) {
    session.document.unrecordedEdit = true;
  }
}

bool multi_edit_has_gesture() noexcept { return g_multiGesture.active; }

bool apply_multi_field_edit(ComponentEditType type, std::size_t fieldOffset,
                            std::size_t fieldSize,
                            const ComponentEditSnapshot &fieldSource) noexcept {
  multi_edit_commit_gesture();
  EditorSession &session = editor_session();
  runtime::World *const world = session.world;
  if ((world == nullptr) || (session.selectedEntityCount == 0U)) {
    return false;
  }
  const void *sourceMember = component_member_ptr(type, fieldSource);
  if (sourceMember == nullptr) {
    return false;
  }
  const auto *sourceBytes =
      static_cast<const std::byte *>(sourceMember) + fieldOffset;

  auto *cmd = new (std::nothrow) MultiComponentEditCommand();
  if (cmd == nullptr) {
    return false;
  }
  cmd->type = type;
  if (!cmd->entries.allocate(session.selectedEntityCount)) {
    delete cmd;
    core::log_message(core::LogLevel::Error, "editor",
                      "multi-edit refused: out of memory for the selection's "
                      "undo record");
    return false;
  }

  for (std::size_t i = 0U; i < session.selectedEntityCount; ++i) {
    const runtime::Entity entity = session.selectedEntities[i];
    if (!world->is_alive(entity)) {
      delete cmd;
      return false;
    }
    ComponentEditSnapshot before{};
    if (!capture_component_snapshot(type, entity, &before)) {
      delete cmd;
      return false;
    }
    ComponentEditSnapshot after = before;
    void *afterMember = component_member_ptr(type, &after);
    if (afterMember == nullptr) {
      delete cmd;
      return false;
    }
    std::memcpy(static_cast<std::byte *>(afterMember) + fieldOffset,
               sourceBytes, fieldSize);

    MultiEditEntry &entry = cmd->entries[cmd->entryCount++];
    entry.entity = entity;
    entry.persistentId = world->persistent_id(entity);
    entry.before = before;
    entry.after = after;
  }

  inspector_commit_pending_edit();
  return session.commandHistory.execute(cmd);
}

bool apply_multi_component_remove(ComponentEditType type) noexcept {
  multi_edit_commit_gesture();
  EditorSession &session = editor_session();
  runtime::World *const world = session.world;
  if ((world == nullptr) || (session.selectedEntityCount == 0U)) {
    return false;
  }

  auto *cmd = new (std::nothrow) MultiComponentEditCommand();
  if (cmd == nullptr) {
    return false;
  }
  cmd->type = type;
  if (!cmd->entries.allocate(session.selectedEntityCount)) {
    delete cmd;
    core::log_message(core::LogLevel::Error, "editor",
                      "multi-edit refused: out of memory for the selection's "
                      "undo record");
    return false;
  }

  for (std::size_t i = 0U; i < session.selectedEntityCount; ++i) {
    const runtime::Entity entity = session.selectedEntities[i];
    if (!world->is_alive(entity)) {
      delete cmd;
      return false;
    }
    ComponentEditSnapshot before{};
    if (!capture_component_snapshot(type, entity, &before)) {
      delete cmd;
      return false; // removal targets only entities that currently have it
    }

    MultiEditEntry &entry = cmd->entries[cmd->entryCount++];
    entry.entity = entity;
    entry.persistentId = world->persistent_id(entity);
    entry.before = before;
    entry.beforeExists = true;
    entry.after = before;
    entry.afterExists = false;
  }

  inspector_commit_pending_edit();
  return session.commandHistory.execute(cmd);
}

bool execute_component_batch(ComponentEditType type,
                             const runtime::Entity *targets, std::size_t count,
                             ComponentChangeFn fill, void *context) noexcept {
  EditorSession &session = editor_session();
  runtime::World *const world = session.world;
  if ((world == nullptr) || (targets == nullptr) || (count == 0U) ||
      (fill == nullptr)) {
    return false;
  }
  auto *cmd = new (std::nothrow) MultiComponentEditCommand();
  if ((cmd == nullptr) || !cmd->entries.allocate(count)) {
    delete cmd;
    core::log_message(core::LogLevel::Error, "editor",
                      "component edit refused: out of memory for its undo "
                      "record");
    return false;
  }
  cmd->type = type;
  for (std::size_t i = 0U; i < count; ++i) {
    const runtime::Entity entity = targets[i];
    if (!world->is_alive(entity)) {
      continue;
    }
    MultiEditEntry &entry = cmd->entries[cmd->entryCount];
    entry.entity = entity;
    entry.persistentId = world->persistent_id(entity);
    entry.beforeExists =
        capture_component_snapshot(type, entity, &entry.before);
    entry.after = entry.before;
    entry.afterExists = entry.beforeExists;
    if (fill(context, entity, entry.beforeExists, entry.before,
             &entry.afterExists, &entry.after)) {
      ++cmd->entryCount;
    }
  }
  if (cmd->entryCount == 0U) {
    delete cmd;
    return false;
  }
  // Open gestures record first, so this command undoes on its own.
  multi_edit_commit_gesture();
  inspector_commit_pending_edit();
  return session.commandHistory.execute(cmd);
}

} // namespace engine::editor
