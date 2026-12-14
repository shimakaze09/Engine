// Implements prefab serializer behavior for the Engine runtime world.

#include "engine/runtime/prefab_serializer.h"

#include <algorithm>
#include <cstddef>
#include <cstdint>
#include <cstdio>
#include <cstring>
#include <memory>
#include <new>

#include "engine/core/json.h"
#include "engine/core/logging.h"
#include "engine/physics/physics.h"
#include "component_registry.h"
#include "engine/runtime/serialization_keys.h"
#include "engine/runtime/world.h"
#include "serialization_util.h"

namespace engine::runtime {

// ---- Registry-driven component codec ----------------------------
// Row membership and order for both prefab directions expand from
// ENGINE_PERSISTENT_COMPONENT_TABLE; each type's prefab wire shape lives
// in the decode/encode pair below (default: object-shaped reflected codec;
// specials: Name's nested object, Script's behaviour list (a string, the
// legacy path object or an array) naming at least one script, Animation's
// string-or-object with a required path, and the custom
// collider/mesh/light/foliage shapes).

/// The document's structure places every member, so a Transform parentId
/// it carries -- an entity of the scene the prefab was captured from, and
/// an unrelated one (or nothing) in the target -- is dropped, with a
/// warning, rather than silently re-parenting the instance. Always true.
bool drop_document_parent(Transform *transform) noexcept {
  if (transform->parentId == core::kInvalidPersistentId) {
    return true;
  }
  char message[176] = {};
  std::snprintf(message, sizeof(message),
                "instantiate_prefab: Transform parentId %u from the source "
                "scene is ignored; the prefab's own structure places the "
                "entity",
                static_cast<unsigned>(transform->parentId));
  core::log_message(core::LogLevel::Warning, "prefab", message);
  transform->parentId = core::kInvalidPersistentId;
  return true;
}

/// Decodes one prefab component value into `out`; non-string shapes
/// require a JSON object, matching the pre-registry per-row validation.
template <typename T>
bool decode_prefab_component(const core::JsonParser &parser,
                             const core::JsonValue &value,
                             const ReflectedComponentDescriptors &descs,
                             std::uint32_t documentVersion, T *out) noexcept {
  if constexpr (std::is_same_v<T, ScriptComponent>) {
    // A prefab's script row names at least one script.
    return read_script_component(parser, value, true, out) &&
           (script_behaviour_count(*out) > 0U);
  } else if constexpr (std::is_same_v<T, AnimationComponent>) {
    return read_animation_component(parser, value, true, out);
  } else if constexpr (std::is_same_v<T, TagSetComponent>) {
    return read_tag_set_component(parser, value, out);
  } else if constexpr (std::is_same_v<T, ScriptPropertiesComponent>) {
    return read_script_properties_component(parser, value, out);
  } else if (value.type != core::JsonValue::Type::Object) {
    return false;
  } else if constexpr (std::is_same_v<T, Transform>) {
    return read_reflected_component(parser, value,
                                    component_descriptor(descs, out), out) &&
           drop_document_parent(out);
  } else if constexpr (std::is_same_v<T, NameComponent>) {
    core::JsonValue nameValue{};
    if (parser.get_object_field(value, "name", &nameValue)) {
      // Strict copy: an authored name that cannot round-trip through the
      // component's fixed field fails the load instead of silently losing
      // bytes a later save would make permanent.
      return parser.copy_string_strict(nameValue, out->name,
                                       sizeof(out->name));
    }
    return true;
  } else if constexpr (std::is_same_v<T, Collider>) {
    return read_collider_component(parser, value, out);
  } else if constexpr (std::is_same_v<T, MeshComponent>) {
    return read_mesh_component(parser, value, out);
  } else if constexpr (std::is_same_v<T, SkyLightComponent>) {
    return read_sky_light_component(parser, value, out);
  } else if constexpr (std::is_same_v<T, NavMeshSurfaceComponent>) {
    return read_nav_mesh_surface_component(parser, value, out);
  } else if constexpr (std::is_same_v<T, LightComponent>) {
    return read_light_component(parser, value, out);
  } else if constexpr (std::is_same_v<T, FoliagePatchComponent>) {
    return read_foliage_patch_component(parser, value, out);
  } else if constexpr (std::is_same_v<T, AudioSourceComponent>) {
    return read_audio_source_component(parser, value, descs, out);
  } else if constexpr (std::is_same_v<T, ParticleEmitterComponent>) {
    return read_particle_emitter_component(parser, value, descs, out);
  } else if constexpr (std::is_same_v<T, MaterialSlotsComponent>) {
    return read_material_slots_component(parser, value, out);
  } else if constexpr (std::is_same_v<T, CameraComponent>) {
    return read_camera_component(parser, value, descs, out);
  } else {
    static_cast<void>(documentVersion);
    return read_reflected_component(parser, value,
                                    component_descriptor(descs, out), out);
  }
}

/// Encodes one prefab component under its registry key; empty
/// Script/Animation paths write nothing, matching the pre-registry writer.
template <typename T>
bool encode_prefab_component(core::JsonWriter &w, const char *key,
                             const ReflectedComponentDescriptors &descs,
                             const T &component) noexcept {
  if constexpr (std::is_same_v<T, NameComponent>) {
    w.write_key(key);
    w.begin_object();
    w.write_string("name", component.name);
    w.end_object();
    return true;
  } else if constexpr (std::is_same_v<T, ScriptComponent>) {
    write_script_component(w, key, component);
    return true;
  } else if constexpr (std::is_same_v<T, Transform>) {
    // Every member's Transform row is written without its parent link: the
    // link is a persistent id of the scene it was captured in and means
    // nothing in any other scene, and the document's structure carries the
    // hierarchy instead.
    Transform root = component;
    root.parentId = core::kInvalidPersistentId;
    return write_reflected_component(
        w, key, component_descriptor(descs, &root), &root);
  } else if constexpr (std::is_same_v<T, AnimationComponent>) {
    write_animation_component(w, key, component);
    return true;
  } else if constexpr (std::is_same_v<T, TagSetComponent>) {
    write_tag_set_component(w, key, component);
    return true;
  } else if constexpr (std::is_same_v<T, ScriptPropertiesComponent>) {
    write_script_properties_component(w, key, component);
    return true;
  } else if constexpr (std::is_same_v<T, Collider>) {
    return write_collider_component(w, component);
  } else if constexpr (std::is_same_v<T, MeshComponent>) {
    write_mesh_component(w, component);
    return true;
  } else if constexpr (std::is_same_v<T, SkyLightComponent>) {
    write_sky_light_component(w, component);
    return true;
  } else if constexpr (std::is_same_v<T, NavMeshSurfaceComponent>) {
    write_nav_mesh_surface_component(w, component);
    return true;
  } else if constexpr (std::is_same_v<T, LightComponent>) {
    write_light_component(w, component);
    return true;
  } else if constexpr (std::is_same_v<T, FoliagePatchComponent>) {
    write_foliage_patch_component(w, component);
    return true;
  } else if constexpr (std::is_same_v<T, AudioSourceComponent>) {
    write_audio_source_component(w, component);
    return true;
  } else if constexpr (std::is_same_v<T, ParticleEmitterComponent>) {
    write_particle_emitter_component(w, component);
    return true;
  } else if constexpr (std::is_same_v<T, MaterialSlotsComponent>) {
    write_material_slots_component(w, component);
    return true;
  } else if constexpr (std::is_same_v<T, CameraComponent>) {
    return write_camera_component(w, descs, component);
  } else {
    return write_reflected_component(
        w, key, component_descriptor(descs, &component), &component);
  }
}


namespace {

constexpr const char *kPrefabLogChannel = "prefab";
/// v5 names mesh and material assets by their persistent reference rather
/// than by a hash of their path, matching scene v6.
constexpr std::uint32_t kPrefabVersion = 5U;
/// The root's transform descendants, parents first: an array of
/// {"parent": N, "components": {...}}, where N names the root as 0 and the
/// k-th descendant as k, always an earlier member. Omitted when the root
/// has none, so a one-entity prefab is the file it always was.
constexpr const char *kDescendantsKey = "descendants";
constexpr const char *kParentKey = "parent";
constexpr const char *kComponentsKey = "components";

void log_prefab_error(const char *message) noexcept {
  core::log_message(core::LogLevel::Error, kPrefabLogChannel, message);
}

/// One member of a saved prefab and its depth below the root.
struct PrefabMember final {
  Entity entity{};
  std::uint32_t depth = 0U;
};

/// Parents before children: by depth below the root, then by entity
/// index, the scene file's order, which a save and a load keep.
bool member_before(const PrefabMember &a, const PrefabMember &b) noexcept {
  return (a.depth != b.depth) ? (a.depth < b.depth)
                              : (a.entity.index < b.entity.index);
}

/// The depth of `entity` below `root` through Transform parent links, or
/// false when `root` is not among its ancestors within `bound` steps.
bool depth_below(const World &world, Entity root, Entity entity,
                 std::size_t bound, std::uint32_t *depth) noexcept {
  Entity current = entity;
  for (std::uint32_t steps = 0U; steps <= bound; ++steps) {
    if (current == root) {
      *depth = steps;
      return true;
    }
    Transform transform{};
    if (!world.get_transform(current, &transform) ||
        (transform.parentId == core::kInvalidPersistentId)) {
      return false;
    }
    current = world.find_entity_by_persistent_id(transform.parentId);
    if (current == kInvalidEntity) {
      return false;
    }
  }
  return false;
}

/// Collects `root` and its transform descendants into `members`, parents
/// first, the root at 0; false on allocation failure.
bool collect_members(const World &world, Entity root,
                     std::unique_ptr<PrefabMember[]> *members,
                     std::size_t *count) noexcept {
  std::size_t alive = 0U;
  world.for_each_alive([&](Entity) noexcept { ++alive; });
  members->reset(new (std::nothrow) PrefabMember[alive]);
  if (*members == nullptr) {
    return false;
  }
  PrefabMember *const out = members->get();
  std::size_t found = 0U;
  world.for_each_alive([&](Entity entity) noexcept {
    std::uint32_t depth = 0U;
    if ((found < alive) && depth_below(world, root, entity, alive, &depth)) {
      out[found++] = PrefabMember{entity, depth};
    }
  });
  std::sort(out, out + found, &member_before);
  *count = found;
  return (found > 0U) && (out[0].entity == root);
}

/// The document index of `member`'s parent among `members`: the member at
/// one depth less whose persistent id the Transform names.
std::uint32_t parent_index(const World &world, const PrefabMember *members,
                           std::size_t count,
                           const PrefabMember &member) noexcept {
  Transform transform{};
  static_cast<void>(world.get_transform(member.entity, &transform));
  const Entity parent = world.find_entity_by_persistent_id(transform.parentId);
  const PrefabMember key{parent, member.depth - 1U};
  const PrefabMember *found =
      std::lower_bound(members, members + count, key, &member_before);
  return static_cast<std::uint32_t>(found - members);
}

/// Refuses, before the destination is touched, a member whose authored
/// state has no prefab representation: heightfield samples and
/// provenance-free custom hull payloads. Builder-provenance hulls rebuild
/// from the serialized descriptor on instantiate and stay savable. Joints
/// are world-level runtime state between two bodies, never part of a
/// component template, so they do not block here.
bool member_is_savable(const World &world, Entity entity) noexcept {
  Collider collider{};
  if (!world.get_collider(entity, &collider)) {
    return true;
  }
  const physics::PhysicsContext &physicsContext = world.physics_context();
  if ((collider.shape == ColliderShape::ConvexHull) &&
      (collider.hullSource == math::HullSource::None) &&
      (physics::get_convex_hull_data(physicsContext, entity) != nullptr)) {
    log_prefab_error("save_prefab refused: the entity's custom convex-hull "
                     "payload cannot be represented by the prefab format");
    return false;
  }
  if ((collider.shape == ColliderShape::Heightfield) &&
      (physics::get_heightfield_data(physicsContext, entity) != nullptr)) {
    log_prefab_error("save_prefab refused: the entity's heightfield payload "
                     "cannot be represented by the prefab format");
    return false;
  }
  return true;
}

/// What reading every member shares: the parsed document and how its
/// components decode.
struct PrefabDocument final {
  const core::JsonParser &parser;
  const ReflectedComponentDescriptors &descs;
  std::uint32_t version = kPrefabVersion;
};

// Each registry row expands to one call of these, so the functions that
// expand the table stay as simple as one row however many rows it has.

template <typename Type, typename Get>
void write_component_row(core::JsonWriter &w, const char *key,
                         const ReflectedComponentDescriptors &descs, Get get,
                         bool *ok) noexcept {
  Type component{};
  if (*ok && get(&component) &&
      !encode_prefab_component(w, key, descs, component)) {
    char message[96] = {};
    std::snprintf(message, sizeof(message), "save_prefab: failed to write %s",
                  key);
    log_prefab_error(message);
    *ok = false;
  }
}

/// Decodes the row's component when `components` holds it and adds it,
/// a Transform hung under `parentId`.
template <typename Type, typename Add>
void read_component_row(const char *key, const PrefabDocument &document,
                        const core::JsonValue &components,
                        PersistentId parentId, Add add, bool *ok) noexcept {
  core::JsonValue value{};
  if (!*ok || !document.parser.get_object_field(components, key, &value)) {
    return;
  }
  Type component{};
  *ok = decode_prefab_component(document.parser, value, document.descs,
                                document.version, &component);
  if constexpr (std::is_same_v<Type, Transform>) {
    component.parentId = parentId;
  }
  *ok = *ok && add(component);
  if (!*ok) {
    char message[96] = {};
    std::snprintf(message, sizeof(message),
                  "instantiate_prefab: failed to load %s", key);
    log_prefab_error(message);
  }
}

/// Writes every persistent component `entity` has as one components
/// object, in registry order.
bool write_member_components(core::JsonWriter &w, const World &world,
                             Entity entity,
                             const ReflectedComponentDescriptors &descs) noexcept {
  w.write_key(kComponentsKey);
  w.begin_object();
  bool ok = true;
#define ENGINE_PREFAB_WRITE_ROW(Type, Key, GetFn, AddFn, RemoveFn)             \
  write_component_row<Type>(                                                   \
      w, Key, descs,                                                           \
      [&](Type *component) noexcept {                                          \
        return world.GetFn(entity, component);                                 \
      },                                                                       \
      &ok);
  ENGINE_PERSISTENT_COMPONENT_TABLE(ENGINE_PREFAB_WRITE_ROW)
#undef ENGINE_PREFAB_WRITE_ROW
  w.end_object();
  return ok;
}

/// Writes the root's components and, when it has any, its descendants.
bool write_prefab_document(core::JsonWriter &w, const World &world,
                           const PrefabMember *members, std::size_t count,
                           const ReflectedComponentDescriptors &descs) noexcept {
  w.begin_object();
  w.write_uint(kSchemaVersionKey, kPrefabVersion);
  if (!write_member_components(w, world, members[0].entity, descs)) {
    return false;
  }
  if (count > 1U) {
    w.begin_array(kDescendantsKey);
    for (std::size_t i = 1U; i < count; ++i) {
      w.begin_object();
      w.write_uint(kParentKey, parent_index(world, members, count, members[i]));
      if (!write_member_components(w, world, members[i].entity, descs)) {
        return false;
      }
      w.end_object();
    }
    w.end_array();
  }
  w.end_object();
  return !w.failed();
}

/// Decodes every component `components` holds onto `entity`, its
/// Transform hung under `parentId`; false, after logging, on the first
/// that will not decode or that the World refuses.
bool add_member_components(World &world, Entity entity,
                           const PrefabDocument &document,
                           const core::JsonValue &components,
                           PersistentId parentId) noexcept {
  bool ok = true;
#define ENGINE_PREFAB_READ_ROW(Type, Key, GetFn, AddFn, RemoveFn)              \
  read_component_row<Type>(                                                    \
      Key, document, components, parentId,                                     \
      [&](const Type &component) noexcept {                                    \
        return world.AddFn(entity, component);                                 \
      },                                                                       \
      &ok);
  ENGINE_PERSISTENT_COMPONENT_TABLE(ENGINE_PREFAB_READ_ROW)
#undef ENGINE_PREFAB_READ_ROW
  return ok;
}

/// Checks the descendants array before anything is created: each member
/// an object naming the root or an earlier member as its parent, with a
/// components object holding the Transform that hangs it there.
bool check_descendants(const core::JsonParser &parser,
                       const core::JsonValue &descendants,
                       std::size_t *count) noexcept {
  if (descendants.type != core::JsonValue::Type::Array) {
    log_prefab_error("instantiate_prefab: 'descendants' must be an array");
    return false;
  }
  *count = parser.array_size(descendants);
  for (std::size_t i = 0U; i < *count; ++i) {
    core::JsonValue member{};
    core::JsonValue parent{};
    core::JsonValue components{};
    core::JsonValue transform{};
    std::uint32_t parentIndex = 0U;
    const bool shaped =
        parser.get_array_element(descendants, i, &member) &&
        (member.type == core::JsonValue::Type::Object) &&
        parser.get_object_field(member, kParentKey, &parent) &&
        parser.as_uint(parent, &parentIndex) && (parentIndex <= i) &&
        parser.get_object_field(member, kComponentsKey, &components) &&
        (components.type == core::JsonValue::Type::Object) &&
        parser.get_object_field(components, "Transform", &transform);
    if (!shaped) {
      char message[224] = {};
      std::snprintf(message, sizeof(message),
                    "instantiate_prefab: descendant %zu must be an object "
                    "whose 'parent' names the root (0) or an earlier "
                    "descendant and whose components hold a Transform",
                    i + 1U);
      log_prefab_error(message);
      return false;
    }
  }
  return true;
}

/// Creates the root's descendants under it, each under the member its
/// "parent" names; false, after logging, when one cannot be made. What
/// was made is left for the caller to destroy with the root.
bool add_descendants(World &world, const PrefabDocument &document,
                     const core::JsonValue &descendants, std::size_t count,
                     Entity *members) noexcept {
  const core::JsonParser &parser = document.parser;
  for (std::size_t i = 0U; i < count; ++i) {
    core::JsonValue member{};
    core::JsonValue parent{};
    core::JsonValue components{};
    std::uint32_t parentIndex = 0U;
    static_cast<void>(parser.get_array_element(descendants, i, &member));
    static_cast<void>(parser.get_object_field(member, kParentKey, &parent));
    static_cast<void>(parser.as_uint(parent, &parentIndex));
    static_cast<void>(
        parser.get_object_field(member, kComponentsKey, &components));
    members[i + 1U] = world.create_scene_object();
    if (members[i + 1U] == kInvalidEntity) {
      log_prefab_error("instantiate_prefab: create_entity failed");
      return false;
    }
    if (!add_member_components(world, members[i + 1U], document, components,
                               world.persistent_id(members[parentIndex]))) {
      static_cast<void>(world.destroy_entity(members[i + 1U]));
      return false;
    }
  }
  return true;
}

/// Reads and parses a prefab document into `parser`, its read tracker
/// attached; false, after logging, when it will not.
bool read_prefab_document(const char *path, std::unique_ptr<char[]> *buf,
                          core::JsonParser *parser,
                          core::JsonReadTracker *readTracker,
                          core::JsonValue *root) noexcept {
  std::size_t size = 0U;
  if (!read_text_file(path, buf, &size)) {
    log_prefab_error("instantiate_prefab: failed to read file");
    return false;
  }
  if (!parser->parse(buf->get(), size)) {
    log_prefab_error("instantiate_prefab: JSON parse error");
    return false;
  }
  if (readTracker->reset_for(buf->get(), size)) {
    parser->set_read_tracker(readTracker);
  }
  const core::JsonValue *rootPtr = parser->root();
  if ((rootPtr == nullptr) || (rootPtr->type != core::JsonValue::Type::Object)) {
    log_prefab_error("instantiate_prefab: JSON root is not an object");
    return false;
  }
  *root = *rootPtr;
  return true;
}

} // namespace

bool save_prefab(const World &world, Entity entity, const char *path) noexcept {
  if (!world.is_alive(entity) || (path == nullptr)) {
    log_prefab_error("save_prefab: invalid entity or null path");
    return false;
  }
  std::unique_ptr<PrefabMember[]> members;
  std::size_t count = 0U;
  if (!collect_members(world, entity, &members, &count)) {
    log_prefab_error("save_prefab: out of memory collecting the entity's "
                     "descendants");
    return false;
  }
  for (std::size_t i = 0U; i < count; ++i) {
    if (!member_is_savable(world, members[i].entity)) {
      return false;
    }
  }
  ReflectedComponentDescriptors descs{};
  if (!find_reflected_component_descriptors(&descs, kPrefabLogChannel)) {
    return false;
  }
  core::JsonWriter w{core::JsonLayout::Lines};
  if (!write_prefab_document(w, world, members.get(), count, descs)) {
    log_prefab_error("save_prefab: JSON serialization failed");
    return false;
  }
  if (!write_text_file(path, w.result(), w.result_size())) {
    log_prefab_error("save_prefab: failed to write file");
    return false;
  }
  return true;
}

Entity instantiate_prefab(World &world, const char *path) noexcept {
  if (path == nullptr) {
    log_prefab_error("instantiate_prefab: null path");
    return kInvalidEntity;
  }
  std::unique_ptr<char[]> buf;
  core::JsonParser parser{};
  core::JsonReadTracker readTracker{};
  core::JsonValue root{};
  if (!read_prefab_document(path, &buf, &parser, &readTracker, &root)) {
    return kInvalidEntity;
  }
  // The revision decides how everything below it is interpreted, so a
  // document this build cannot read is refused before an instance exists.
  std::uint32_t documentVersion = kPrefabVersion;
  if (!schema_version_supported(parser, root, kPrefabVersion, "prefab",
                                kPrefabLogChannel, &documentVersion)) {
    return kInvalidEntity;
  }
  core::JsonValue componentsVal{};
  if (!parser.get_object_field(root, kComponentsKey, &componentsVal) ||
      (componentsVal.type != core::JsonValue::Type::Object)) {
    log_prefab_error("instantiate_prefab: missing 'components' key");
    return kInvalidEntity;
  }
  core::JsonValue descendants{};
  std::size_t descendantCount = 0U;
  if (parser.get_object_field(root, kDescendantsKey, &descendants) &&
      !check_descendants(parser, descendants, &descendantCount)) {
    return kInvalidEntity;
  }
  ReflectedComponentDescriptors descs{};
  std::unique_ptr<Entity[]> members(new (std::nothrow)
                                        Entity[descendantCount + 1U]);
  if ((members == nullptr) ||
      !find_reflected_component_descriptors(&descs, kPrefabLogChannel)) {
    log_prefab_error("instantiate_prefab: out of memory or no descriptors");
    return kInvalidEntity;
  }
  members[0] = world.create_scene_object();
  if (members[0] == kInvalidEntity) {
    log_prefab_error("instantiate_prefab: create_entity failed");
    return kInvalidEntity;
  }
  // Every descendant hangs under the root, so destroying the root takes
  // all of them: a document that fails part way leaves nothing behind.
  const PrefabDocument document{parser, descs, documentVersion};
  if (!add_member_components(world, members[0], document, componentsVal,
                             core::kInvalidPersistentId) ||
      !add_descendants(world, document, descendants, descendantCount,
                       members.get())) {
    static_cast<void>(world.destroy_entity(members[0]));
    return kInvalidEntity;
  }
  static_cast<void>(report_unread_document_keys(
      root, readTracker, "prefab", path, kPrefabLogChannel, nullptr));
  return members[0];
}

} // namespace engine::runtime
