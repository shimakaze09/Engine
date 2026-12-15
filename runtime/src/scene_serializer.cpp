// Implements scene serializer behavior for the Engine runtime world.

#include "engine/runtime/scene_serializer.h"

#include "engine/runtime/animation_system.h"

#include <algorithm>
#include <cstddef>
#include <cstdint>
#include <cstdio>
#include <cstring>
#include <memory>
#include <new>
#include <utility>

#include "component_registry.h"
#include "scene_component_codec.h"
#include "engine/content/asset_catalog.h"
#include "engine/core/diagnostic.h"
#include "engine/core/json.h"
#include "engine/core/logging.h"
#include "engine/core/reflect.h"
#include "engine/core/vfs.h"
#include "engine/math/quat.h"
#include "engine/math/vec2.h"
#include "engine/math/vec3.h"
#include "engine/math/vec4.h"
#include "engine/physics/physics.h"
#include "engine/runtime/physics_bridge.h"
#include "engine/runtime/reflect_types.h"
#include "engine/runtime/serialization_keys.h"
#include "engine/runtime/world.h"
#include "serialization_util.h"

namespace engine::runtime {

namespace {

constexpr const char *kSceneLogChannel = "scene";

/// The seed every scene load and world reset starts the gameplay random
/// stream from, so opening a scene twice plays it the same way. Zero is a
/// seed like any other here — the stream is filled through splitmix64,
/// which has no zero fixed point. An author who wants a different run
/// each time calls engine.set_seed.
constexpr std::uint64_t kSceneRandomSeed = 0U;
constexpr const char *kEntitiesKey = "entities";
constexpr const char *kGravityKey = "gravity";

// File IO and vec/quat/foliage JSON helpers are shared with the prefab
// serializer via serialization_util.h.

bool log_scene_error(const char *message) noexcept {
  if (message != nullptr) {
    core::log_message(core::LogLevel::Error, kSceneLogChannel, message);
  }

  return false;
}

/// Records one reference finding in the report (when given) and logs it
/// as a warning naming the entity and field.
void report_reference(core::ValidationReport *report, const char *code,
                      const char *field, const char *key,
                      PersistentId entityPersistentId,
                      const char *what) noexcept {
  if (report != nullptr) {
    static_cast<void>(report->add(core::ValidationSeverity::Warning, code, key,
                                  entityPersistentId));
  }
  char message[320] = {};
  std::snprintf(message, sizeof(message), "%s (entity %u, %s = %s)", what,
                entityPersistentId, field, key);
  core::Diagnostic record =
      core::make_diagnostic(core::LogLevel::Warning, kSceneLogChannel, message);
  record.kind = core::FailureKind::NotFound;
  record.entityPersistentId = entityPersistentId;
  std::snprintf(record.field, sizeof(record.field), "%s", field);
  core::log_diagnostic(record);
}

/// True when the path sits under a mounted prefix and names no file; an
/// unmounted prefix cannot be judged and is left alone.
bool mounted_path_missing(const char *path) noexcept {
  char osPath[1024] = {};
  return core::vfs_resolve_os_path(path, osPath, sizeof(osPath)) &&
         !core::vfs_file_exists(path);
}

/// Checks every reference the staged scene carries and records the ones
/// that resolve to nothing. The scene still loads: a dangling parent
/// roots its child, a missing script, controller or .navmesh stays
/// authored, and the report says so.
void validate_scene_references(const World &staged,
                               core::ValidationReport *report) noexcept {
  staged.for_each_alive([&](Entity entity) noexcept {
    const PersistentId id = staged.persistent_id(entity);
    Transform transform{};
    if (staged.get_transform(entity, &transform) &&
        (transform.parentId != kInvalidPersistentId) &&
        (staged.find_entity_by_persistent_id(transform.parentId) ==
         kInvalidEntity)) {
      char key[32] = {};
      std::snprintf(key, sizeof(key), "%u", transform.parentId);
      report_reference(report, "dangling_parent", "parentId", key, id,
                       "scene parent names no entity; child loads as a root");
    }
    const ScriptComponent *script = staged.get_script_component_ptr(entity);
    const std::size_t behaviours =
        (script != nullptr) ? script_behaviour_count(*script) : 0U;
    for (std::size_t b = 0U; b < behaviours; ++b) {
      const char *path = script->behaviours[b].scriptPath;
      if (mounted_path_missing(path)) {
        report_reference(report, "missing_script", "scriptPath", path, id,
                         "scene script path names no file");
      }
    }
    const AnimationComponent *animation =
        staged.get_animation_component_ptr(entity);
    if ((animation != nullptr) && (animation->controllerPath[0] != '\0') &&
        mounted_path_missing(animation->controllerPath)) {
      report_reference(report, "missing_controller", "controllerPath",
                       animation->controllerPath, id,
                       "scene animation controller path names no file");
    }
    NavMeshSurfaceComponent surface{};
    if (staged.has_nav_mesh_surface(entity) &&
        staged.get_nav_mesh_surface(entity, &surface) &&
        (surface.navMeshPath[0] != '\0') &&
        mounted_path_missing(surface.navMeshPath)) {
      report_reference(report, "missing_nav_mesh", "navMeshPath",
                       surface.navMeshPath, id,
                       "scene navigation surface names no .navmesh file; "
                       "bake it to write one");
    }
  });
}

/// Checks one authored asset reference against the catalog and records
/// it when it names nothing, or names an asset of another type. A nil
/// reference is an empty slot, not a finding.
void check_asset_reference(const content::AssetCatalog &catalog,
                           const core::AssetRef &ref,
                           content::AssetTypeTag expected, const char *field,
                           const char *missingCode, PersistentId id,
                           core::ValidationReport *report) noexcept {
  if (!core::asset_ref_is_valid(ref)) {
    return;
  }
  char key[content::kAssetRefTextLength + 1U] = {};
  static_cast<void>(content::format_asset_ref(ref, key, sizeof(key)));
  const content::AssetMetadata *metadata =
      content::find_asset_metadata_by_ref(&catalog, ref);
  if ((metadata == nullptr) ||
      (metadata->assetId == content::kInvalidAssetId)) {
    report_reference(report, missingCode, field, key, id,
                     "scene asset reference names no catalogued asset");
    return;
  }
  if (metadata->typeTag != expected) {
    report_reference(report, "wrong_asset_type", field, key, id,
                     "scene asset reference names an asset of another type");
  }
}

/// What one entity's components load against.
struct EntityLoad final {
  const core::JsonParser &parser;
  const ReflectedComponentDescriptors &descs;
  std::uint32_t documentVersion;
  World &world;
};

/// Adds to `entity` each registry component `components` holds; the name
/// of the first that does not decode or add, or nullptr when all did.
const char *load_entity_components(const EntityLoad &load,
                                   const core::JsonValue &components,
                                   Entity entity) noexcept {
  const char *failedRow = nullptr;
  static_cast<void>(visit_component_rows([&](auto row) noexcept {
    using Row = decltype(row);
    typename Row::Component component{};
    core::JsonValue value{};
    const bool loaded =
        !load.parser.get_object_field(
            components,
            scene_component_key<typename Row::Component>(Row::key()),
            &value) ||
        (decode_scene_component(load.parser, value, load.descs,
                                load.documentVersion, &component) &&
         (load.world.*Row::kAdd)(entity, component));
    failedRow = loaded ? nullptr : Row::kName;
    return loaded;
  }));
  return failedRow;
}

bool deserialize_scene_entities(const core::JsonParser &parser,
                                const core::JsonValue &entities,
                                const ReflectedComponentDescriptors &descs,
                                std::uint32_t documentVersion,
                                World &targetWorld) noexcept {
  const std::size_t entityCount = parser.array_size(entities);
  for (std::size_t i = 0U; i < entityCount; ++i) {
    core::JsonValue entityValue{};
    if (!parser.get_array_element(entities, i, &entityValue) ||
        (entityValue.type != core::JsonValue::Type::Object)) {
      return log_scene_error("entity entry must be an object");
    }

    PersistentId persistentId = kInvalidPersistentId;
    core::JsonValue persistentIdValue{};
    if (parser.get_object_field(entityValue, kPersistentIdKey,
                                &persistentIdValue)) {
      if (!parser.as_uint(persistentIdValue, &persistentId)) {
        return log_scene_error("persistentId must be a uint");
      }

      if ((persistentId != kInvalidPersistentId) &&
          (targetWorld.find_entity_by_persistent_id(persistentId) !=
           kInvalidEntity)) {
        return log_scene_error("duplicate persistentId in scene");
      }
    }

    const Entity entity =
        (persistentId != kInvalidPersistentId)
            ? targetWorld.create_scene_object_with_persistent_id(persistentId)
            : targetWorld.create_scene_object();
    if (entity == kInvalidEntity) {
      return log_scene_error("failed to allocate entity while loading scene");
    }

    core::JsonValue components{};
    if (!parser.get_object_field(entityValue, kComponentsKey, &components)) {
      continue;
    }

    if (components.type != core::JsonValue::Type::Object) {
      targetWorld.destroy_entity(entity);
      return log_scene_error("components field must be an object");
    }

    const char *failedRow = load_entity_components(
        EntityLoad{parser, descs, documentVersion, targetWorld}, components,
        entity);
    if (failedRow != nullptr) {
      targetWorld.destroy_entity(entity);
      char message[128] = {};
      std::snprintf(message, sizeof(message), "failed to load %s", failedRow);
      return log_scene_error(message);
    }
  }

  return true;
}

/// Counts alive entities carrying the component through the public get
/// accessor, so commit invariants can compare worlds without new World API.
template <typename Component>
std::size_t count_components(const World &world,
                             bool (World::*getComponent)(Entity, Component *)
                                 const noexcept) noexcept {
  std::size_t count = 0U;
  world.for_each_alive([&](Entity entity) noexcept {
    Component component{};
    if ((world.*getComponent)(entity, &component)) {
      ++count;
    }
  });
  return count;
}

/// True when source and target agree on the per-type component count for
/// every persistent-component registry row; a mismatch means the commit copy
/// lost or invented data. Expanded from ENGINE_PERSISTENT_COMPONENT_TABLE so
/// a new component type cannot be silently missed here.
bool world_component_counts_match(const World &sourceWorld,
                                  const World &targetWorld) noexcept {
  const auto matches = [&](auto getComponent) noexcept {
    return count_components(sourceWorld, getComponent) ==
           count_components(targetWorld, getComponent);
  };
  // One entry per row rather than a chain of &&, which would add to the
  // function's complexity with every component the registry gains.
#define ENGINE_PCR_COUNT_MATCH(Type, Key, GetFn, AddFn, RemoveFn)              \
  matches(&World::GetFn),
  const bool rowMatches[] = {
      ENGINE_PERSISTENT_COMPONENT_TABLE(ENGINE_PCR_COUNT_MATCH)};
#undef ENGINE_PCR_COUNT_MATCH
  return std::ranges::all_of(rowMatches, [](bool match) { return match; });
}

/// Copies one component type between worlds through the World get/add pair.
/// Returns true when the source entity has no such component or the copy
/// succeeded; false only when a present component fails to add.
template <typename Component>
bool copy_component(
    const World &sourceWorld, World &targetWorld, Entity sourceEntity,
    Entity targetEntity,
    bool (World::*getComponent)(Entity, Component *) const noexcept,
    bool (World::*addComponent)(Entity, const Component &) noexcept) noexcept {
  Component component{};
  if ((sourceWorld.*getComponent)(sourceEntity, &component) &&
      !(targetWorld.*addComponent)(targetEntity, component)) {
    return false;
  }
  return true;
}

bool copy_world_contents(const World &sourceWorld,
                         World &targetWorld) noexcept {
  bool success = true;

  sourceWorld.for_each_alive([&](Entity sourceEntity) noexcept {
    if (!success) {
      return;
    }

    const PersistentId persistentId = sourceWorld.persistent_id(sourceEntity);
    const Entity targetEntity =
        targetWorld.create_entity_with_persistent_id(persistentId);
    if (targetEntity == kInvalidEntity) {
      success = false;
      return;
    }

    // One registry row per copyable component type; copy_component supplies
    // the guard/copy body once and ENGINE_PERSISTENT_COMPONENT_TABLE keeps
    // the row set complete by construction.
    const auto copy = [&](auto getComponent, auto addComponent) noexcept {
      return copy_component(sourceWorld, targetWorld, sourceEntity,
                            targetEntity, getComponent, addComponent);
    };
    success = visit_component_rows([&](auto row) noexcept {
      using Row = decltype(row);
      return copy(Row::kGet, Row::kAdd);
    });
  });

  // Timers deliberately do not ride the commit copy: they are runtime-only
  // state a freshly staged world never carries.

  // World gravity rides the commit copy like the components do.
  if (success) {
    math::Vec3 gravity = physics::kDefaultGravity;
    if (get_gravity(sourceWorld, &gravity.x, &gravity.y, &gravity.z)) {
      set_gravity(targetWorld, gravity.x, gravity.y, gravity.z);
    }
  }

  return success;
}

bool serialize_scene_to_writer(const World &world,
                               core::JsonWriter *outWriter) noexcept {
  if (outWriter == nullptr) {
    return false;
  }

  if (world.current_phase() != WorldPhase::Input) {
    core::log_message(core::LogLevel::Warning, kSceneLogChannel,
                      "save_scene requires world Idle phase");
    return false;
  }

  // A save must not claim success while dropping live authored state:
  // refuse before the destination file or buffer is touched.
  const SceneSaveBlockers blockers = collect_scene_save_blockers(world);
  if ((blockers.customHullPayloads > 0U) ||
      (blockers.heightfieldPayloads > 0U) || (blockers.activeJoints > 0U)) {
    char message[256];
    std::snprintf(message, sizeof(message),
                  "save_scene refused: %zu custom convex-hull payload(s), "
                  "%zu heightfield payload(s), and %zu active physics "
                  "joint(s) cannot be represented by the scene format; "
                  "remove them (or stop the running simulation) and save "
                  "again",
                  blockers.customHullPayloads, blockers.heightfieldPayloads,
                  blockers.activeJoints);
    core::log_message(core::LogLevel::Error, kSceneLogChannel, message);
    return false;
  }

  ReflectedComponentDescriptors descs{};
  if (!find_reflected_component_descriptors(&descs, kSceneLogChannel)) {
    return false;
  }

  core::JsonWriter &writer = *outWriter;
  writer.reset();
  writer.begin_object();
  writer.write_uint(kSchemaVersionKey, kCurrentSceneVersion);

  // World gravity is authored state; written only when it differs from the
  // default so existing scenes stay byte-identical.
  math::Vec3 gravity = physics::kDefaultGravity;
  static_cast<void>(get_gravity(world, &gravity.x, &gravity.y, &gravity.z));
  if ((gravity.x != physics::kDefaultGravity.x) ||
      (gravity.y != physics::kDefaultGravity.y) ||
      (gravity.z != physics::kDefaultGravity.z)) {
    write_vec3(writer, kGravityKey, gravity);
  }

  writer.begin_array(kEntitiesKey);

  bool writeFailed = false;
  world.for_each_alive([&](Entity entity) {
    if (writeFailed) {
      return;
    }

    writer.begin_object();
    writer.write_uint(kPersistentIdKey, world.persistent_id(entity));

    writer.write_key(kComponentsKey);
    writer.begin_object();

    if (!visit_component_rows([&](auto row) noexcept {
          using Row = decltype(row);
          typename Row::Component component{};
          return !(world.*Row::kGet)(entity, &component) ||
                 encode_scene_component(
                     writer,
                     scene_component_key<typename Row::Component>(Row::key()),
                     descs, component);
        })) {
      writeFailed = true;
      return;
    }

    writer.end_object();
    writer.end_object();
    writeFailed = writer.failed();
  });

  writer.end_array();

  // Timers are runtime-only, per-scene state and are deliberately not
  // serialized: a callback has no stable identity the format
  // could restore, and the canonical load path clears the scripting timer
  // registry anyway. Scripts re-arm their timers in on_begin_play.
  writer.end_object();

  if (writeFailed || !writer.ok()) {
    core::log_message(core::LogLevel::Error, kSceneLogChannel,
                      "failed to build scene JSON");
    return false;
  }

  return true;
}

} // namespace

/// Collects the live state save_scene would refuse to drop. Hull
/// payloads with builder provenance rebuild from the serialized descriptor
/// on every install path, so only provenance-free payloads count.
SceneSaveBlockers collect_scene_save_blockers(const World &world) noexcept {
  SceneSaveBlockers blockers{};
  const physics::PhysicsContext &context = world.physics_context();
  const physics::PhysicsShapeStore *store = context.shapeStore.get();
  if (store == nullptr) {
    return blockers;
  }

  // Payload tables are compacted on removal, but a payload only blocks
  // while a live collider of the matching shape still consumes it.
  for (std::size_t i = 0U; i < store->convexHullCount; ++i) {
    const Entity entity = store->convexHullEntity[i];
    Collider collider{};
    if (world.is_alive(entity) && world.get_collider(entity, &collider) &&
        (collider.shape == ColliderShape::ConvexHull) &&
        (collider.hullSource == math::HullSource::None)) {
      ++blockers.customHullPayloads;
    }
  }
  for (std::size_t i = 0U; i < store->heightfieldCount; ++i) {
    const Entity entity = store->heightfieldEntity[i];
    Collider collider{};
    if (world.is_alive(entity) && world.get_collider(entity, &collider) &&
        (collider.shape == ColliderShape::Heightfield)) {
      ++blockers.heightfieldPayloads;
    }
  }
  // jointCount is a slot high-water mark; removed joints leave inactive
  // slots behind, so only active slots hold droppable state.
  for (std::size_t i = 0U; i < context.jointCount; ++i) {
    if (store->joints[i].active) {
      ++blockers.activeJoints;
    }
  }
  return blockers;
}

/// Resets this object back to its reusable empty state for world.
/// Declared reset order: beforeTeardown first — while the outgoing
/// entities and their script modules are still
/// alive, this is where process_pending_scene_op dispatches on_end_play —
/// then entities, the phase-independent destructive teardown, so component
/// removal releases its physics/camera bookkeeping while those managers
/// still exist, then the scene-authored physics state (gravity and joints,
/// which load_scene replaces through the commit copy and a reset must
/// match), timers, cameras, the content epoch, and last
/// the animation controller registry, which must only reset once no
/// component can still hold a controllerSlot into it.
void reset_world(World &world, SceneTeardownHook beforeTeardown) noexcept {
  if (beforeTeardown != nullptr) {
    beforeTeardown();
  }
  world.reset_all_entities();
  if (world.alive_entity_count() != 0U) {
    core::log_message(core::LogLevel::Error, kSceneLogChannel,
                      "reset_world left surviving entities");
  }

  physics::reset_physics_content(world.physics_context());
  world.timer_manager().clear();
  world.camera_manager().clear();
  world.seed_random(kSceneRandomSeed);
  world.mark_content_replaced(world.content_epoch());
  reset_anim_controllers();
}

/// Saves the requested resource for scene.
core::FileReadResult document_fingerprint(const char *path,
                                          core::FileFingerprint *out) noexcept {
  if ((path == nullptr) || (out == nullptr)) {
    return core::FileReadResult::Unreadable;
  }
  char resolved[kMaxDocumentOsPath] = {};
  return core::file_fingerprint(
      resolve_document_path(path, resolved, sizeof(resolved)), out);
}

bool save_scene(const World &world, const char *path) noexcept {
  if (path == nullptr) {
    core::log_message(core::LogLevel::Error, kSceneLogChannel,
                      "save_scene called with null path");
    return false;
  }

  // A scene file is read and merged by people: one field per line.
  core::JsonWriter writer{core::JsonLayout::Lines};
  if (!serialize_scene_to_writer(world, &writer)) {
    return false;
  }

  if (!write_text_file(path, writer.result(), writer.result_size())) {
    core::log_message(core::LogLevel::Error, kSceneLogChannel,
                      "failed to write scene file");
    return false;
  }

  return true;
}

/// Saves the requested resource for scene.
bool save_scene(const World &world, char *buffer, std::size_t capacity,
                std::size_t *outSize) noexcept {
  if ((buffer == nullptr) || (outSize == nullptr) || (capacity < 2U)) {
    core::log_message(core::LogLevel::Error, kSceneLogChannel,
                      "save_scene called with invalid output buffer");
    return false;
  }

  core::JsonWriter writer{};
  if (!serialize_scene_to_writer(world, &writer)) {
    return false;
  }

  const std::size_t resultSize = writer.result_size();
  if ((resultSize + 1U) > capacity) {
    core::log_message(core::LogLevel::Error, kSceneLogChannel,
                      "output scene buffer capacity is too small");
    return false;
  }

  std::memcpy(buffer, writer.result(), resultSize);
  buffer[resultSize] = '\0';
  *outSize = resultSize;
  return true;
}

bool save_scene(const World &world, std::unique_ptr<char[]> *outBuffer,
                std::size_t *outSize) noexcept {
  if ((outBuffer == nullptr) || (outSize == nullptr)) {
    core::log_message(core::LogLevel::Error, kSceneLogChannel,
                      "save_scene called with no output");
    return false;
  }
  core::JsonWriter writer{};
  if (!serialize_scene_to_writer(world, &writer)) {
    return false;
  }
  const std::size_t resultSize = writer.result_size();
  std::unique_ptr<char[]> buffer(new (std::nothrow) char[resultSize + 1U]);
  if (buffer == nullptr) {
    core::log_message(core::LogLevel::Error, kSceneLogChannel,
                      "save_scene: out of memory for the scene document");
    return false;
  }
  std::memcpy(buffer.get(), writer.result(), resultSize);
  buffer[resultSize] = '\0';
  *outBuffer = std::move(buffer);
  *outSize = resultSize;
  return true;
}

namespace {

/// The body of both load_scene overloads; `documentPath` names the file
/// in diagnostics, or nullptr for a buffer.
bool load_scene_document(World &world, const char *buffer, std::size_t size,
                         const char *documentPath,
                         SceneTeardownHook beforeTeardown,
                         core::ValidationReport *outReport) noexcept;

} // namespace

/// Loads the requested resource for scene.
bool load_scene(World &world, const char *path,
                SceneTeardownHook beforeTeardown,
                core::ValidationReport *outReport) noexcept {
  if (path == nullptr) {
    core::log_message(core::LogLevel::Error, kSceneLogChannel,
                      "load_scene called with null path");
    return false;
  }

  std::size_t fileSize = 0U;
  std::unique_ptr<char[]> fileBuffer{};
  if (!read_text_file(path, &fileBuffer, &fileSize)) {
    core::log_message(core::LogLevel::Error, kSceneLogChannel,
                      "failed to read scene file");
    return false;
  }

  return load_scene_document(world, fileBuffer.get(), fileSize, path,
                             beforeTeardown, outReport);
}

/// Loads the requested resource for scene. Declared reset order:
/// every validation and staging step below runs on a scratch World and
/// never touches the caller's world, so a failure returns false with the
/// outgoing scene completely untouched and beforeTeardown never called;
/// only once the replacement content is fully staged and invariant-checked
/// does beforeTeardown fire (outgoing entities and modules still alive)
/// immediately before the destructive `world = *committedWorld` commit.
bool load_scene(World &world, const char *buffer, std::size_t size,
                SceneTeardownHook beforeTeardown,
                core::ValidationReport *outReport) noexcept {
  return load_scene_document(world, buffer, size, nullptr, beforeTeardown,
                             outReport);
}

namespace {

bool load_scene_document(World &world, const char *buffer, std::size_t size,
                         const char *documentPath,
                         SceneTeardownHook beforeTeardown,
                         core::ValidationReport *outReport) noexcept {
  if (outReport != nullptr) {
    *outReport = core::ValidationReport{};
  }
  if ((buffer == nullptr) || (size == 0U)) {
    core::log_message(core::LogLevel::Error, kSceneLogChannel,
                      "load_scene called with invalid input buffer");
    return false;
  }

  if (world.current_phase() != WorldPhase::Input) {
    core::log_message(core::LogLevel::Warning, kSceneLogChannel,
                      "load_scene requires world Idle phase");
    return false;
  }

  core::JsonParser parser{};
  if (!parser.parse(buffer, size)) {
    core::log_message(core::LogLevel::Error, kSceneLogChannel,
                      "malformed scene JSON");
    return false;
  }
  // Every member a reader looks up is recorded, so the keys none looked up
  // are reported once the entities are staged.
  core::JsonReadTracker readTracker{};
  if (readTracker.reset_for(buffer, size)) {
    parser.set_read_tracker(&readTracker);
  }

  const core::JsonValue *root = parser.root();
  if ((root == nullptr) || (root->type != core::JsonValue::Type::Object)) {
    core::log_message(core::LogLevel::Error, kSceneLogChannel,
                      "scene root must be an object");
    return false;
  }

  std::uint32_t documentVersion = kCurrentSceneVersion;
  if (!schema_version_supported(parser, *root, kCurrentSceneVersion, "scene",
                                kSceneLogChannel, &documentVersion)) {
    return false;
  }

  core::JsonValue entities{};
  if (!parser.get_object_field(*root, kEntitiesKey, &entities) ||
      (entities.type != core::JsonValue::Type::Array)) {
    core::log_message(core::LogLevel::Error, kSceneLogChannel,
                      "scene JSON must include entities array");
    return false;
  }

  ReflectedComponentDescriptors descs{};
  if (!find_reflected_component_descriptors(&descs, kSceneLogChannel)) {
    return false;
  }

  std::unique_ptr<World> stagedWorld(new (std::nothrow) World());
  if (stagedWorld == nullptr) {
    core::log_message(core::LogLevel::Error, kSceneLogChannel,
                      "failed to allocate staged world for scene load");
    return false;
  }

  // World gravity: optional root field, default when absent. Read before
  // the entities: an older document's bodies are migrated against it.
  core::JsonValue gravityValue{};
  if (parser.get_object_field(*root, kGravityKey, &gravityValue)) {
    math::Vec3 gravity{};
    if (!read_vec3(parser, gravityValue, &gravity)) {
      return log_scene_error("invalid gravity field");
    }
    set_gravity(*stagedWorld, gravity.x, gravity.y, gravity.z);
  }

  if (!deserialize_scene_entities(parser, entities, descs, documentVersion,
                                  *stagedWorld)) {
    return false;
  }
  validate_scene_references(*stagedWorld, outReport);
  static_cast<void>(report_unread_document_keys(
      *root, readTracker, "scene", documentPath, kSceneLogChannel, outReport));

  // Legacy "timers" blocks are ignored:
  // the serialized timing carried no callback identity, so a restored
  // timer could never fire on the production load path — it was cleared or
  // dropped inert. Timers are runtime-only state; scripts re-arm them in
  // on_begin_play.
  core::JsonValue timersArray{};
  if (parser.get_object_field(*root, "timers", &timersArray) &&
      (timersArray.type == core::JsonValue::Type::Array) &&
      (parser.array_size(timersArray) > 0U)) {
    core::log_message(core::LogLevel::Info, kSceneLogChannel,
                      "scene carries a legacy timers block; timers are "
                      "runtime-only state and are not restored (issue #209)");
  }

  std::unique_ptr<World> committedWorld(new (std::nothrow) World());
  if (committedWorld == nullptr) {
    core::log_message(core::LogLevel::Error, kSceneLogChannel,
                      "failed to allocate committed world for scene load");
    return false;
  }

  if (!copy_world_contents(*stagedWorld, *committedWorld)) {
    core::log_message(core::LogLevel::Error, kSceneLogChannel,
                      "failed to commit loaded scene");
    return false;
  }

  if ((committedWorld->alive_entity_count() !=
       stagedWorld->alive_entity_count()) ||
      !world_component_counts_match(*stagedWorld, *committedWorld)) {
    core::log_message(core::LogLevel::Error, kSceneLogChannel,
                      "scene commit invariant mismatch after copy");
    return false;
  }

  const std::uint32_t previousEpoch = world.content_epoch();

  // Staging fully succeeded and passed its invariant checks, so the
  // transition is now guaranteed to commit: dispatch on_end_play to the
  // still-alive outgoing world before it is overwritten.
  if (beforeTeardown != nullptr) {
    beforeTeardown();
  }

  // The World's id policy is the caller's (the editor draws authored ids
  // scattered), not the scene's: it survives the replacement.
  committedWorld->set_persistent_id_policy(world.persistent_id_policy());
  world = *committedWorld;
  // Explicitly, not by inheriting the staged world's untouched default:
  // where the random stream stands is simulation state, and a scene that
  // opens twice has to play the same way both times.
  world.seed_random(kSceneRandomSeed);
  world.mark_content_replaced(previousEpoch);
  // The replaced world's components are gone, so their cached animation
  // controllers are released; the loaded scene's components re-acquire
  // lazily on the next animation update (controllerSlot is runtime state
  // and never serialized).
  reset_anim_controllers();
  return true;
}

} // namespace

void validate_scene_asset_references(const World &world,
                                     const content::AssetCatalog &catalog,
                                     core::ValidationReport *report) noexcept {
  using content::AssetTypeTag;
  world.for_each_alive([&](Entity entity) noexcept {
    const PersistentId id = world.persistent_id(entity);
    const MeshComponent *mesh = world.get_mesh_component_ptr(entity);
    if (mesh != nullptr) {
      check_asset_reference(catalog, mesh->meshRef, AssetTypeTag::Mesh, "mesh",
                            "missing_mesh", id, report);
      check_asset_reference(catalog, mesh->materialRef, AssetTypeTag::Material,
                            "material", "missing_material", id, report);
    }
    SkyLightComponent sky{};
    if (world.get_sky_light_component(entity, &sky)) {
      check_asset_reference(catalog, sky.environmentRef,
                            AssetTypeTag::Environment, "environment",
                            "missing_environment", id, report);
    }
    const PostVolumeComponent *volume = world.get_post_volume_ptr(entity);
    if (volume != nullptr) {
      check_asset_reference(catalog, volume->profileRef,
                            AssetTypeTag::PostProfile, "profile",
                            "missing_post_profile", id, report);
    }
    const MeshScatterComponent *scatter = world.get_mesh_scatter_ptr(entity);
    if (scatter != nullptr) {
      check_asset_reference(catalog, scatter->meshRef, AssetTypeTag::Mesh,
                            "scatter mesh", "missing_mesh", id, report);
      check_asset_reference(catalog, scatter->materialRef,
                            AssetTypeTag::Material, "scatter material",
                            "missing_material", id, report);
    }
    DecalComponent decal{};
    if (world.get_decal(entity, &decal)) {
      check_asset_reference(catalog, decal.materialRef, AssetTypeTag::Material,
                            "decal material", "missing_material", id, report);
    }
    const FoliagePatchComponent *foliage =
        world.get_foliage_patch_component_ptr(entity);
    if (foliage != nullptr) {
      for (const core::AssetRef &lod : foliage->meshRefs) {
        check_asset_reference(catalog, lod, AssetTypeTag::Mesh, "meshRefs",
                              "missing_mesh", id, report);
      }
    }
    const MaterialSlotsComponent *slots = world.get_material_slots_ptr(entity);
    for (std::size_t i = 0U; (slots != nullptr) && (i < slots->kSlots); ++i) {
      check_asset_reference(catalog, slots->materialRefs[i],
                            AssetTypeTag::Material, "material slot",
                            "missing_material", id, report);
    }
  });
}

} // namespace engine::runtime
