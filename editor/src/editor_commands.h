// Declares the editor's undoable edit commands and component snapshot
// helpers shared by the inspector, hierarchy, and viewport panels.
// Split out of editor.cpp (REVIEW_FINDINGS A3).

#pragma once

#include <array>
#include <cstddef>
#include <cstdint>
#include <memory>
#include <new>

#include "editor_component_registry.h"
#include "editor_session.h"

namespace engine::editor {

/// Resolves a command's target: by persistent id when one was captured
/// (so undo/redo survives the entity being deleted and re-created) with no
/// raw-handle fallback, because generations reset when a scene load
/// replaces the world's contents; a handle-only command (no id captured)
/// keeps its recorded handle and stale generations are rejected downstream.
runtime::Entity resolve_command_target(
    runtime::Entity entity, runtime::PersistentId persistentId) noexcept;

/// Undoable transform edit stored as before/after local TRS values.
struct TransformEditCommand final : EditorCommand {
  runtime::Entity entity{};
  runtime::PersistentId persistentId = runtime::kInvalidPersistentId;
  runtime::Transform oldTransform{};
  runtime::Transform newTransform{};

  bool execute() noexcept override {
    return (editor_session().world != nullptr) &&
           editor_session().world->add_transform(
               resolve_command_target(entity, persistentId), newTransform);
  }

  bool undo() noexcept override {
    return (editor_session().world != nullptr) &&
           editor_session().world->add_transform(
               resolve_command_target(entity, persistentId), oldTransform);
  }
  std::size_t memory_bytes() const noexcept override { return sizeof(*this); }
};

// ComponentEditType, ComponentEditSnapshot, capture_component_snapshot, and
// apply_component_snapshot are generated from the persistent-component
// registry in editor_component_registry.h so a new registry row
// automatically gains an inspector edit slot instead of requiring a matching
// hand-written branch in every one of these switches.

/// Adds the component of `type` with `after`'s values through the command
/// history so the edit is undoable.
void execute_component_add(runtime::Entity entity, ComponentEditType type,
                           const ComponentEditSnapshot &after) noexcept;
/// Removes the component of `type` through the command history.
void execute_component_remove(runtime::Entity entity,
                              ComponentEditType type) noexcept;

/// Undoable add/remove/edit of one component, stored as before/after
/// snapshots.
struct ComponentEditCommand final : EditorCommand {
  runtime::Entity entity{};
  runtime::PersistentId persistentId = runtime::kInvalidPersistentId;
  ComponentEditType type = ComponentEditType::Transform;
  bool beforeExists = false;
  bool afterExists = false;
  ComponentEditSnapshot before{};
  ComponentEditSnapshot after{};

  bool execute() noexcept override { return apply_state(afterExists, after); }

  bool undo() noexcept override { return apply_state(beforeExists, before); }

  std::size_t memory_bytes() const noexcept override { return sizeof(*this); }

private:
  /// Applies one endpoint of the edit. Removing a component that is
  /// already absent on the live target counts as applied — the desired
  /// end state holds (e.g. undoing an add after the entity was re-created
  /// without the component).
  bool apply_state(bool exists,
                   const ComponentEditSnapshot &snapshot) noexcept {
    const runtime::Entity target =
        resolve_command_target(entity, persistentId);
    if (apply_component_snapshot(type, target, exists, snapshot)) {
      return true;
    }
    if (exists || (editor_session().world == nullptr) ||
        !editor_session().world->is_alive(target)) {
      return false;
    }
    ComponentEditSnapshot current{};
    return !capture_component_snapshot(type, target, &current);
  }
};

/// Undoable reparent that keeps the child where it is in the world, as
/// Unity's SetParent (worldPositionStays), Godot's reparent and Unreal's
/// attach do: it stores the child's whole local transform before and
/// after, the after one recomputed against the new parent. add_transform
/// enforces the dynamic-body-root rule, so an invalid reparent fails and
/// the command records no change.
struct ReparentCommand final : EditorCommand {
  runtime::Entity child{};
  runtime::PersistentId childPersistentId = runtime::kInvalidPersistentId;
  runtime::Transform before{};
  runtime::Transform after{};

  bool execute() noexcept override;
  bool undo() noexcept override;
  std::size_t memory_bytes() const noexcept override { return sizeof(*this); }
};

/// Reparents through the command history, keeping the child's world
/// position, rotation and scale; under a parent whose non-uniform scale is
/// rotated against the child, where no local TRS reproduces the child's
/// shape, the position and rotation are kept and a Warning says the scale
/// is approximate. False when the child has no transform, the parent is
/// invalid or has a degenerate (zero) scale, or the reparent would cycle.
bool execute_reparent(runtime::Entity child,
                      runtime::Entity newParent) noexcept;

/// Undoable scene-object creation (optionally carrying an initial mesh
/// and collider for asset/primitive spawns, or one component of any type);
/// redo re-creates the entity under its original persistent id so later
/// history entries keep resolving. Hull payloads ride Collider::hullSource —
/// World::add_collider rebuilds them on every execute, so the command
/// carries no hull state.
struct EntityCreateCommand final : EditorCommand {
  runtime::PersistentId persistentId = runtime::kInvalidPersistentId;
  runtime::NameComponent name{};
  runtime::Transform transform{};
  bool hasMesh = false;
  runtime::MeshComponent mesh{};
  bool hasCollider = false;
  runtime::Collider colliderComponent{};
  /// The member of `component` that is added; nullptr adds none.
  ComponentEditType componentType = ComponentEditType::Name;
  std::unique_ptr<ComponentEditSnapshot> component{};

  bool execute() noexcept override;
  bool undo() noexcept override;
  std::size_t memory_bytes() const noexcept override {
    return sizeof(*this) +
           ((component != nullptr) ? sizeof(ComponentEditSnapshot) : 0U);
  }
};

/// One captured subtree member of a deleted entity: its persistent id
/// plus every component present at delete time.
struct EntityDeleteRecord final {
  runtime::PersistentId persistentId = runtime::kInvalidPersistentId;
  std::array<bool, kComponentEditTypeCount> present{};
  ComponentEditSnapshot components{};
};

/// Undoable deletion of a forest of subtrees, one per deleted root, backed
/// by parent-before-child records; undo re-creates every member under its
/// original persistent id so parent links and cross-references survive the
/// round trip. Execute resolves every root before destroying any, so a
/// stale root refuses the whole command; a destroy that fails part-way
/// restores the roots already destroyed. The restore is transactional:
/// when any member or component cannot be re-created, every member
/// restored so far is destroyed again and the step reports failure.
struct EntityDeleteCommand final : EditorCommand {
  std::unique_ptr<EntityDeleteRecord[]> records{};
  std::size_t recordCount = 0U;
  /// Where each root's subtree starts in `records`; one entry per root.
  std::unique_ptr<std::size_t[]> rootRecords{};
  std::size_t rootCount = 0U;

  bool execute() noexcept override;
  bool undo() noexcept override;
  std::size_t memory_bytes() const noexcept override {
    return sizeof(*this) + (recordCount * sizeof(EntityDeleteRecord)) +
           (rootCount * sizeof(std::size_t));
  }
};

/// One member of a duplicated subtree: the components copied from the
/// source member, the source's persistent id (so references inside the
/// copy can be pointed at the copies), the persistent id the copy was
/// given on its first execute (so redo re-creates it under the same id,
/// and later history entries keep resolving), and which record holds its
/// parent copy.
struct EntityDuplicateRecord final {
  static constexpr std::size_t kNoParentRecord = static_cast<std::size_t>(-1);

  runtime::PersistentId sourcePersistentId = runtime::kInvalidPersistentId;
  runtime::PersistentId persistentId = runtime::kInvalidPersistentId;
  /// Index of this member's parent within the same command; kNoParentRecord
  /// for a duplicated root, whose parent link is copied verbatim and so
  /// still names an entity outside the copy.
  std::size_t parentRecord = kNoParentRecord;
  std::array<bool, kComponentEditTypeCount> present{};
  ComponentEditSnapshot components{};
};

/// Undoable duplication of a forest of transform subtrees, one per copied
/// root: every persistent component is copied through the registry, the
/// copies get fresh persistent ids, internal parent links are remapped
/// onto the copies (each root keeps its source's parent), an entity
/// reference that points inside the copy (a mesh's scene-capture source)
/// is pointed at the copy, and each root copy gets a name no other entity
/// holds. Every member is created before any component is applied, and a
/// member or component that cannot be created destroys what this execute
/// made and reports failure, so history never records a partial copy.
struct EntityDuplicateCommand final : EditorCommand {
  std::unique_ptr<EntityDuplicateRecord[]> records{};
  std::size_t recordCount = 0U;
  /// Where each root's subtree starts in `records`; one entry per root.
  std::unique_ptr<std::size_t[]> rootRecords{};
  std::size_t rootCount = 0U;

  bool execute() noexcept override;
  bool undo() noexcept override;
  std::size_t memory_bytes() const noexcept override {
    return sizeof(*this) + (recordCount * sizeof(EntityDuplicateRecord)) +
           (rootCount * sizeof(std::size_t));
  }
};

/// Captures the entity's transform subtree into a duplicate command; null
/// on allocation failure or when the entity is not alive.
EntityDuplicateCommand *
build_entity_duplicate_command(runtime::Entity entity) noexcept;
/// Captures `entities` as a forest into one duplicate command, with the
/// same forest rules as build_entity_delete_command: a listed entity whose
/// ancestor is also listed is copied with that ancestor. Null on
/// allocation failure or when no listed entity is alive.
EntityDuplicateCommand *
build_entity_duplicate_command(const runtime::Entity *entities,
                               std::size_t count) noexcept;
/// Duplicates the entity subtree through the command history; returns the
/// root copy (kInvalidEntity on failure).
runtime::Entity execute_entity_duplicate(runtime::Entity entity) noexcept;
/// Duplicates the whole selection as one undoable command and selects the
/// root copies; false, with the world untouched, when nothing is selected
/// or the copy is refused.
bool execute_selection_duplicate() noexcept;
/// Executes a built duplicate command through the history and makes its
/// root copies the selection. Takes ownership of `command`; false, with
/// the world untouched, when it is refused.
bool execute_duplicate_and_select(EntityDuplicateCommand *command) noexcept;

/// Where a created entity goes. With a `parent` it is created under it,
/// at the parent's origin, as Unity's Create Empty Child and a child 3D
/// Object are; otherwise at `position` when `hasPosition` (a Scene view
/// right-click's ground point); otherwise where each creator puts it by
/// default.
struct EntitySpawnPlacement final {
  runtime::Entity parent = runtime::kInvalidEntity;
  bool hasPosition = false;
  math::Vec3 position{};
};

/// Applies `placement` to a new entity's transform: parented at the
/// parent's origin, or at the placement's position with `lift` metres added
/// to its height (a primitive's to rest on the ground), or left as it came.
/// False when a parent is named but is not alive.
bool place_new_entity(const runtime::World &world,
                      const EntitySpawnPlacement &placement, float lift,
                      runtime::Transform *transform) noexcept;

/// Creates a scene object with a default name through the command history,
/// at the world origin unless `placement` says otherwise; returns the new
/// entity (kInvalidEntity on failure, or when the parent is not alive).
runtime::Entity
execute_entity_create(const EntitySpawnPlacement &placement = {}) noexcept;
/// Copies the file stem of a virtual asset path into a name component
/// ("assets/props/rock.mesh" names the entity "rock"), logging a warning
/// when the stem does not fit whole.
void make_asset_spawn_name(const char *virtualPath,
                           runtime::NameComponent *outName) noexcept;

/// Dispatches the content browser's typed double-click/Open action for
/// `entry` through its production entry point: a prefab or cooked mesh is
/// placed through execute_asset_place and becomes the selection; a scene
/// routes through the gated open flow (request_scene_open), which may defer
/// behind the unsaved-change prompt instead of switching immediately; a
/// material, Particle System or Post Profile opens in its editor; every
/// other kind only updates the browser selection. Always updates
/// selectedAssetPath. Returns false only when a placement failed.
bool execute_asset_open(const AssetIndexEntry &entry) noexcept;

/// Enumerates the built-in blockout primitives the editor can spawn.
enum class EditorPrimitive : std::uint8_t {
  Cube,
  Sphere,
  Cylinder,
  Capsule,
  Pyramid,
  Plane,
};

/// Spawns the built-in primitive as an undoable scene object (mesh plus
/// the matching collider; cylinder/pyramid hull payloads are rebuilt on
/// every execute) resting on the ground plane at the editor camera's
/// focus point, or at the placement's position or under its parent;
/// returns the new entity (kInvalidEntity on failure).
runtime::Entity
execute_primitive_spawn(EditorPrimitive primitive,
                        const EntitySpawnPlacement &placement = {}) noexcept;
/// Captures the entity's transform subtree into a delete command; null on
/// allocation failure or when the entity is not alive.
EntityDeleteCommand *
build_entity_delete_command(runtime::Entity entity) noexcept;
/// Captures `entities` as a forest into one delete command: an entity
/// whose ancestor is also listed goes with that ancestor, dead or repeated
/// entries are skipped, and each root takes its whole subtree. Null on
/// allocation failure or when no listed entity is alive.
EntityDeleteCommand *
build_entity_delete_command(const runtime::Entity *entities,
                            std::size_t count) noexcept;
/// Deletes the entity subtree through the command history. Refused, with
/// an Error logged and the world untouched, when the capture cannot be
/// allocated or the entity is not alive.
bool execute_entity_delete(runtime::Entity entity) noexcept;
/// Deletes the whole selection as one undoable command, after committing
/// any open Inspector or gizmo gesture, and clears the selection. False,
/// with the world untouched, when nothing is selected or the capture
/// cannot be allocated.
bool execute_selection_delete() noexcept;

/// Repairs what a field written into `*after`, a copy of `before`, leaves
/// wrong: a changed controller path drops the cached controller binding and
/// state-machine position, a typed inverse inertia becomes the author's own
/// (Authored Inertia), and a rotation is renormalized, or `before`'s where
/// it is zero. Every way a field is edited runs it before the World sees
/// the component: one entity's, several entities' and a running game's.
void sanitize_staged_component(ComponentEditType type,
                               const ComponentEditSnapshot &before,
                               ComponentEditSnapshot *after) noexcept;
/// Applies an inspector field edit through World validation immediately
/// and folds it into the pending edit gesture (opened on the first change,
/// keyed by target entity + component type; a different key commits the
/// previous gesture first), after sanitize_staged_component. Returns false
/// when the world rejected the value.
bool inspector_stage_component_edit(
    runtime::Entity entity, ComponentEditType type,
    const ComponentEditSnapshot &before,
    const ComponentEditSnapshot &after) noexcept;
/// Commits the pending edit gesture (if any) to the command history as one
/// undoable command spanning the gesture's opening snapshot to the
/// entity's current component value.
void inspector_commit_pending_edit() noexcept;
/// Drops the pending edit gesture without recording it (world rebind or
/// scene replacement invalidates the captured target).
void inspector_abandon_pending_edit() noexcept;
/// True when an inspector edit gesture is pending.
bool inspector_has_pending_edit() noexcept;

/// Records a completed direct transform write (the viewport gizmo drag)
/// as one undoable command from `before` to `after`; a pending inspector
/// gesture is committed first so no command ever executes across an open
/// gesture. False when the world is unbound or the command could
/// not be recorded, in which case nothing is applied.
bool execute_transform_edit(runtime::Entity entity,
                            const runtime::Transform &before,
                            const runtime::Transform &after) noexcept;

/// Viewport gizmo gesture, fed once per frame with the entity under the
/// gizmo, whether ImGuizmo is manipulating it, and that entity's local
/// transform before this frame's manipulation is applied. Opens on the
/// first manipulating frame, recording the target identity with its
/// pre-drag transform; closes on the first non-manipulating frame (or a
/// target change) as one transform edit against the recorded target, so
/// a start transform can never pair with whatever entity is selected at
/// release.
void gizmo_track_gesture(runtime::Entity target, bool manipulating,
                         const runtime::Transform &current) noexcept;
/// Closes an open gizmo gesture now, recording it against its own target.
void gizmo_commit_gesture() noexcept;
/// Drops the gizmo gesture without recording it: the world's contents are
/// being replaced (scene switch, Play, Stop, world rebind).
void gizmo_abandon_gesture() noexcept;
/// True while a gizmo gesture is open.
bool gizmo_has_gesture() noexcept;

/// Test hook: the next `count` command allocations fail as if out of
/// memory, so the refuse and unrecorded-edit paths are exercisable.
void editor_commands_inject_allocation_failures(std::size_t count) noexcept;
/// Consumes one injected allocation failure when any is outstanding.
/// False means the caller must behave as if the allocation failed.
bool editor_command_allocation_allowed() noexcept;

/// Every command allocation funnels through here so the out-of-memory
/// paths are reachable from a test; a failed allocation is never a
/// license to mutate the world outside the history.
template <typename Command> Command *allocate_command() noexcept {
  if (!editor_command_allocation_allowed()) {
    return nullptr;
  }
  return new (std::nothrow) Command();
}

/// Returns the default-valued snapshot used when adding a component.
ComponentEditSnapshot default_component_snapshot(
    runtime::Entity entity, ComponentEditType type) noexcept;
/// Formats the default display name for a newly created entity.
void make_default_entity_name(std::uint32_t entityIndex,
                              runtime::NameComponent *outName) noexcept;

} // namespace engine::editor
