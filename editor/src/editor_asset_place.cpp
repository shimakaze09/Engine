// Places prefabs, cooked meshes and models from the Assets panel as one
// undoable step. Every placement is captured into a single duplicate
// record and run through EntityDuplicateCommand, so placing, undoing and
// redoing an instance share the tested create/rollback path of Duplicate
// and Paste rather than a second entity-creation routine.

#include "editor_asset_place.h"

#include <cstdio>
#include <cstring>
#include <memory>
#include <new>

#include "editor_asset_imports.h"
#include "editor_asset_packer.h"
#include "editor_component_registry.h"
#include "editor_cook_output.h"
#include "editor_reimport.h"
#include "editor_session.h"
#include "engine/content/asset_sidecar.h"
#include "engine/core/json.h"
#include "engine/core/logging.h"
#include "engine/core/vfs.h"
#include "engine/runtime/editor_asset_service.h"
#include "engine/runtime/editor_bridge.h"
#include "engine/runtime/prefab_serializer.h"
#include "imgui.h"

namespace engine::editor {
namespace {

constexpr std::size_t slot_of(ComponentEditType type) noexcept {
  return static_cast<std::size_t>(type);
}

/// Logs why a placement was refused, naming the asset.
void log_refusal(const char *virtualPath, const char *reason) noexcept {
  char message[kReimportPathBytes + kReimportMessageBytes + 64U] = {};
  std::snprintf(message, sizeof(message), "cannot place '%s': %s",
                (virtualPath != nullptr) ? virtualPath : "", reason);
  core::log_message(core::LogLevel::Warning, "editor", message);
}

/// Copies `path` with its final suffix (from the last '.') replaced by
/// `suffix`; false when the result does not fit whole.
bool replace_suffix(const char *path, const char *suffix, char *out,
                    std::size_t capacity) noexcept {
  const char *dot = std::strrchr(path, '.');
  const char *slash = std::strrchr(path, '/');
  const std::size_t stemLength =
      ((dot != nullptr) && ((slash == nullptr) || (dot > slash)))
          ? static_cast<std::size_t>(dot - path)
          : std::strlen(path);
  const int written = std::snprintf(out, capacity, "%.*s%s",
                                    static_cast<int>(stemLength), path, suffix);
  return (written > 0) && (static_cast<std::size_t>(written) < capacity);
}

/// The folder part of a virtual path ("assets/props/rock.mesh" gives
/// "assets/props"); empty for a bare file name.
void folder_of(const char *path, char *out, std::size_t capacity) noexcept {
  const char *slash = std::strrchr(path, '/');
  const std::size_t length =
      (slash != nullptr) ? static_cast<std::size_t>(slash - path) : 0U;
  std::snprintf(out, capacity, "%.*s", static_cast<int>(length), path);
}

/// True when the controller file at `controllerPath` names `skeletonPath`
/// as its skeleton.
bool controller_drives_skeleton(const char *controllerPath,
                                const char *skeletonPath) noexcept {
  char *text = nullptr;
  std::size_t size = 0U;
  if (!core::vfs_read_text(controllerPath, &text, &size)) {
    return false;
  }
  bool drives = false;
  core::JsonParser parser{};
  if (parser.parse(text, size) && (parser.root() != nullptr)) {
    core::JsonValue value{};
    char skeleton[256] = {};
    drives = parser.get_object_field(*parser.root(), "skeleton", &value) &&
             parser.copy_string_strict(value, skeleton, sizeof(skeleton)) &&
             (std::strcmp(skeleton, skeletonPath) == 0);
  }
  core::vfs_free(text);
  return drives;
}

/// Finds the one animation controller beside a skinned mesh: the mesh's
/// skeleton is `<stem>.skel`, and a controller in the same folder that
/// names it drives it. With none or several, nothing is chosen (several
/// are logged, since picking one would be a guess). Unity's model import
/// likewise adds an Animator but leaves its controller to the author
/// unless one is set; here a lone controller is the author's evident
/// choice.
bool find_controller_for_mesh(const char *meshPath, char *out,
                              std::size_t capacity) noexcept {
  char skeletonPath[512] = {};
  if (!replace_suffix(meshPath, ".skel", skeletonPath, sizeof(skeletonPath)) ||
      !core::vfs_file_exists(skeletonPath)) {
    return false;
  }
  char folder[512] = {};
  folder_of(meshPath, folder, sizeof(folder));
  std::size_t found = 0U;
  for (std::size_t i = 0U; i < asset_index_count(); ++i) {
    const AssetIndexEntry *entry = asset_index_entry(i);
    char entryFolder[512] = {};
    if ((entry == nullptr) ||
        (entry->kind != content::AssetTypeTag::AnimationController)) {
      continue;
    }
    folder_of(entry->virtualPath, entryFolder, sizeof(entryFolder));
    if ((std::strcmp(entryFolder, folder) != 0) ||
        !controller_drives_skeleton(entry->virtualPath, skeletonPath)) {
      continue;
    }
    if (found == 0U) {
      const int written =
          std::snprintf(out, capacity, "%s", entry->virtualPath);
      if ((written <= 0) || (static_cast<std::size_t>(written) >= capacity)) {
        return false;
      }
    }
    ++found;
  }
  if (found > 1U) {
    char message[640] = {};
    std::snprintf(message, sizeof(message),
                  "%zu animation controllers drive '%s'; the placed mesh "
                  "gets none, so add an Animation component and choose one",
                  found, skeletonPath);
    core::log_message(core::LogLevel::Info, "editor", message);
  }
  return found == 1U;
}

/// Captures a prefab's whole instance, its root and every descendant, as
/// a duplicate command by instantiating it once and reading it back. The
/// scratch instance is destroyed at once, so the world is left as it was
/// and the history records the placement as one create. Null, after
/// logging why, when the prefab does not load or the command cannot be
/// allocated.
EntityDuplicateCommand *capture_prefab(runtime::World &world,
                                       const char *prefabPath) noexcept {
  const runtime::Entity scratch =
      runtime::instantiate_prefab(world, prefabPath);
  if (scratch == runtime::kInvalidEntity) {
    log_refusal(prefabPath, "the prefab did not load (see the error above)");
    return nullptr;
  }
  EntityDuplicateCommand *const command =
      build_entity_duplicate_command(scratch);
  static_cast<void>(world.destroy_entity(scratch));
  if (command == nullptr) {
    log_refusal(prefabPath,
                "it could not be recorded for undo (out of memory)");
  }
  return command;
}

/// Fills `record` with a mesh entity: a name from the file at `path`, which
/// the author placed, the mesh, and the controller beside the mesh when one
/// drives its skeleton.
bool capture_mesh(const char *path, const char *meshPath,
                  EntityDuplicateRecord *record) noexcept {
  const std::uint64_t assetId = runtime::editor_request_mesh_asset(meshPath);
  if (assetId == 0ULL) {
    return false;
  }
  record->present[slot_of(ComponentEditType::Transform)] = true;
  record->present[slot_of(ComponentEditType::Name)] = true;
  make_asset_spawn_name(path, &record->components.name);
  record->present[slot_of(ComponentEditType::Mesh)] = true;
  record->components.mesh.meshAssetId = assetId;
  record->components.mesh.meshRef = runtime::editor_asset_ref(assetId);
  char controller[runtime::AnimationComponent::kMaxPathLength + 1U] = {};
  if (find_controller_for_mesh(meshPath, controller, sizeof(controller))) {
    record->present[slot_of(ComponentEditType::Animation)] = true;
    std::snprintf(record->components.animation.controllerPath,
                  sizeof(record->components.animation.controllerPath), "%s",
                  controller);
  }
  return true;
}

/// Logs why the model at `path`, `osPath` on disk, has no mesh to place: its
/// import is still to come or did not work, or nothing has started one.
void log_unimported(const char *path, const char *osPath) noexcept {
  const EditorSession &session = editor_session();
  if (session.imports.status().noPacker) {
    log_refusal(path, kNoPackerText);
    return;
  }
  const ReimportJob *job = session.reimport.latest_for(osPath);
  const bool cooking =
      (job != nullptr) && ((job->state == ReimportState::Queued) ||
                           (job->state == ReimportState::Running));
  if (cooking || session.imports.pending(path)) {
    log_refusal(path, "the model is still being imported");
    return;
  }
  const char *why = ((job != nullptr) && (job->state == ReimportState::Failed))
                        ? job->message
                        : session.imports.failure(path);
  if (why == nullptr) {
    log_refusal(path, "the model has no cooked mesh; Reimport in the "
                      "Inspector makes it");
    return;
  }
  char reason[kReimportMessageBytes + 32U] = {};
  std::snprintf(reason, sizeof(reason), "the model was not imported: %.*s",
                static_cast<int>(std::strcspn(why, "\r\n")), why);
  log_refusal(path, reason);
}

/// Writes to `out` the project path of the mesh cooked from the model at
/// `path`, which need not be beside it or share its name. False, after
/// logging why, when the model has none.
bool find_cooked_mesh(const char *path, char *out,
                      std::size_t capacity) noexcept {
  constexpr const char *kOutside = "it is outside the project's assets";
  char source[kReimportPathBytes] = {};
  char mesh[kReimportPathBytes] = {};
  char why[kReimportMessageBytes] = {};
  if (!core::vfs_resolve_os_path(path, source, sizeof(source))) {
    log_refusal(path, kOutside);
    return false;
  }
  if (!cook_output_path(source, mesh, sizeof(mesh), why, sizeof(why))) {
    log_refusal(path, why);
    return false;
  }
  content::AssetSidecar model{};
  static_cast<void>(content::read_asset_sidecar(source, &model));
  if (!core::os_file_exists(mesh) || cooked_from_another(mesh, model.guid)) {
    log_unimported(path, source);
    return false;
  }
  if (!asset_virtual_path(mesh, out, capacity)) {
    log_refusal(path, kOutside);
    return false;
  }
  return true;
}

/// A one-entity duplicate command for the mesh `path` names, or the mesh
/// cooked from it when `path` is its source model. Null, after logging
/// why, when there is no such mesh or no memory for the command.
EntityDuplicateCommand *capture_mesh_command(const char *path,
                                             bool isSource) noexcept {
  char meshPath[512] = {};
  if (!isSource) {
    std::snprintf(meshPath, sizeof(meshPath), "%s", path);
  } else if (!find_cooked_mesh(path, meshPath, sizeof(meshPath))) {
    return nullptr;
  }
  auto *command = allocate_command<EntityDuplicateCommand>();
  if (command != nullptr) {
    command->records.reset(new (std::nothrow) EntityDuplicateRecord[1]);
    command->rootRecords.reset(new (std::nothrow) std::size_t[1]);
  }
  if ((command == nullptr) || (command->records == nullptr) ||
      (command->rootRecords == nullptr)) {
    delete command;
    log_refusal(path, "it could not be recorded for undo (out of memory)");
    return nullptr;
  }
  if (!capture_mesh(path, meshPath, &command->records[0])) {
    delete command;
    return nullptr;
  }
  command->recordCount = 1U;
  command->rootRecords[0] = 0U;
  command->rootCount = 1U;
  return command;
}

} // namespace

bool asset_entry_is_placeable(const AssetIndexEntry &entry) noexcept {
  return (entry.kind == content::AssetTypeTag::Prefab) ||
         (entry.kind == content::AssetTypeTag::Mesh);
}

bool make_asset_place_payload(const AssetIndexEntry &entry,
                              AssetPlacePayload *out) noexcept {
  if ((out == nullptr) || !asset_entry_is_placeable(entry) ||
      (entry.virtualPath[0] == '\0')) {
    return false;
  }
  *out = AssetPlacePayload{};
  std::memcpy(out->virtualPath, entry.virtualPath, sizeof(out->virtualPath));
  out->virtualPath[sizeof(out->virtualPath) - 1U] = '\0';
  out->kind = entry.kind;
  out->isSource = entry.isSource;
  return true;
}

void asset_place_drag_source(const AssetIndexEntry &entry) noexcept {
  AssetPlacePayload payload{};
  if (!make_asset_place_payload(entry, &payload) ||
      !ImGui::BeginDragDropSource()) {
    return;
  }
  ImGui::SetDragDropPayload(kAssetPlacePayloadType, &payload, sizeof(payload));
  ImGui::TextUnformatted(entry.name);
  ImGui::EndDragDropSource();
}

bool accept_asset_place_payload(AssetPlacePayload *out) noexcept {
  const ImGuiPayload *payload =
      ImGui::AcceptDragDropPayload(kAssetPlacePayloadType);
  if ((out == nullptr) || (payload == nullptr) || (payload->Data == nullptr) ||
      (payload->DataSize != static_cast<int>(sizeof(AssetPlacePayload)))) {
    return false;
  }
  std::memcpy(out, payload->Data, sizeof(AssetPlacePayload));
  out->virtualPath[sizeof(out->virtualPath) - 1U] = '\0';
  return true;
}

runtime::Entity
execute_asset_instantiate(const AssetPlacePayload &asset,
                          const EntitySpawnPlacement &placement) noexcept {
  runtime::World *const world = editor_session().world;
  const char *const path = asset.virtualPath;
  if ((world == nullptr) || (path[0] == '\0')) {
    return runtime::kInvalidEntity;
  }
  if (!world_is_editable()) {
    log_refusal(path, "the scene can be edited only while stopped");
    return runtime::kInvalidEntity;
  }
  if ((placement.parent != runtime::kInvalidEntity) &&
      !world->is_alive(placement.parent)) {
    log_refusal(path, "the parent it was dropped on no longer exists");
    return runtime::kInvalidEntity;
  }
  inspector_commit_pending_edit();
  gizmo_commit_gesture();

  EntityDuplicateCommand *command = nullptr;
  if (asset.kind == content::AssetTypeTag::Prefab) {
    command = capture_prefab(*world, path);
  } else if (asset.kind == content::AssetTypeTag::Mesh) {
    // A model places the mesh cooked from it, which the runtime loads.
    command = capture_mesh_command(path, asset.isSource);
  } else {
    log_refusal(path, "only prefabs, meshes and models can be placed");
  }
  if (command == nullptr) {
    return runtime::kInvalidEntity;
  }
  EntityDuplicateRecord &record = command->records[command->rootRecords[0]];

  // A prefab keeps its own rotation and scale; only where it stands
  // changes. Under a parent it sits at the parent's origin, as the Create
  // menu's children do.
  runtime::Transform &transform = record.components.transform;
  record.present[slot_of(ComponentEditType::Transform)] = true;
  transform.parentId = runtime::kInvalidPersistentId;
  if (placement.parent != runtime::kInvalidEntity) {
    transform.position = math::Vec3(0.0F, 0.0F, 0.0F);
    transform.parentId = world->persistent_id(placement.parent);
  } else if (placement.hasPosition) {
    transform.position = placement.position;
  }
  if (!record.present[slot_of(ComponentEditType::Name)]) {
    record.present[slot_of(ComponentEditType::Name)] = true;
    make_asset_spawn_name(path, &record.components.name);
  }
  if (!execute_duplicate_and_select(command)) {
    log_refusal(path, "the entity could not be created");
    return runtime::kInvalidEntity;
  }
  // A successful execute leaves the command in the history, which owns it
  // from here; its root record holds the id the instance was given.
  return world->find_entity_by_persistent_id(record.persistentId);
}

runtime::Entity execute_asset_place(const AssetIndexEntry &entry) noexcept {
  AssetPlacePayload asset{};
  if (!make_asset_place_payload(entry, &asset)) {
    return runtime::kInvalidEntity;
  }
  const renderer::CameraState camera =
      editor_camera_state(editor_session().editorCamera);
  EntitySpawnPlacement placement{};
  placement.hasPosition = true;
  placement.position = math::Vec3(camera.target.x, 0.0F, camera.target.z);
  return execute_asset_instantiate(asset, placement);
}

} // namespace engine::editor
