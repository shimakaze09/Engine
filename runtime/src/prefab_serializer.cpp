// Implements prefab serializer behavior for the Engine runtime world.

#include "engine/runtime/prefab_serializer.h"

#include <algorithm>
#include <cstddef>
#include <cstdint>
#include <cstdio>
#include <cstring>
#include <memory>
#include <new>
#include <utility>

#include "component_registry.h"
#include "engine/content/cook_contract.h"
#include "engine/core/json.h"
#include "engine/core/logging.h"
#include "engine/physics/physics.h"
#include "engine/runtime/serialization_keys.h"
#include "engine/runtime/world.h"
#include "scene_component_codec.h"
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
  } else {
    // Every other row reads as a scene's does.
    return decode_scene_component(parser, value, descs, documentVersion, out);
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
  } else if constexpr (std::is_same_v<T, Transform>) {
    // Every member's Transform row is written without its parent link: the
    // link is a persistent id of the scene it was captured in and means
    // nothing in any other scene, and the document's structure carries the
    // hierarchy instead.
    Transform root = component;
    root.parentId = core::kInvalidPersistentId;
    return write_reflected_component(w, key, component_descriptor(descs, &root),
                                     &root);
  } else {
    // Every other row writes as a scene's does.
    return encode_scene_component(w, key, descs, component);
  }
}


namespace {

constexpr const char *kPrefabLogChannel = "prefab";
/// v6: mesh and material assets are named by their persistent reference,
/// and a mesh's scene-capture source by the member position an entity
/// property uses, so neither carries an id of the scene it was saved from.
constexpr std::uint32_t kPrefabVersion = 6U;
/// The root's transform descendants, parents first: an array of
/// {"parent": N, "components": {...}}, where N names the root as 0 and the
/// k-th descendant as k, always an earlier member. Omitted when the root
/// has none, so a one-entity prefab is the file it always was.
constexpr const char *kDescendantsKey = "descendants";
constexpr const char *kParentKey = "parent";
// kComponentsKey, a scene's "components", is scene_component_codec.h's.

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

template <typename Type, typename Get, typename Prepare>
void write_component_row(core::JsonWriter &w, const char *key,
                         const ReflectedComponentDescriptors &descs, Get get,
                         Prepare prepare, bool *ok) noexcept {
  Type component{};
  if (*ok && get(&component) && prepare(&component) &&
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

/// Logs a dropped entity reference of a prefab member: `what` names it.
void warn_dropped_reference(const char *when, const char *what,
                            const char *name) noexcept {
  char message[192] = {};
  std::snprintf(message, sizeof(message),
                "%s: %s '%s' names an entity outside the prefab, which it "
                "cannot keep; it is left empty",
                when, what, name);
  core::log_message(core::LogLevel::Warning, kPrefabLogChannel, message);
}

/// The position among `members` of the entity `world` gives `id`, 1 for
/// the root; 0 when no member has it.
std::uint32_t member_position(const World &world, const PrefabMember *members,
                              std::size_t count, std::uint32_t id) noexcept {
  const Entity target = world.find_entity_by_persistent_id(id);
  for (std::size_t position = 0U;
       (target != kInvalidEntity) && (position < count); ++position) {
    if (members[position].entity == target) {
      return static_cast<std::uint32_t>(position + 1U);
    }
  }
  return 0U;
}

/// The persistent id of the member at `position`, 1 for the root; 0 when
/// it names no member.
std::uint32_t member_id(const World &world, const Entity *members,
                        std::size_t count, std::uint32_t position) noexcept {
  return ((position == 0U) || (position > count))
             ? 0U
             : world.persistent_id(members[position - 1U]);
}

/// In a prefab an entity property names another member by its position,
/// 1 for the root, since a persistent id of the scene it was saved from
/// means nothing where it is placed, as Unity keeps a prefab's references
/// inside the prefab. Rewrites `properties`' entity values from ids of
/// `world` to positions among `members`; one naming an entity outside the
/// prefab is dropped with a Warning. True: the row is always written.
bool to_member_positions(const World &world, const PrefabMember *members,
                         std::size_t count,
                         ScriptPropertiesComponent *properties) noexcept {
  std::uint32_t kept = 0U;
  for (std::uint32_t i = 0U; i < properties->count; ++i) {
    ScriptPropertiesComponent::Override entry = properties->overrides[i];
    if (entry.value.type == math::ScriptPropertyType::Entity) {
      entry.value.entity =
          member_position(world, members, count, entry.value.entity);
      if (entry.value.entity == 0U) {
        warn_dropped_reference("save_prefab", "entity property", entry.name);
        continue;
      }
    }
    properties->overrides[kept++] = entry;
  }
  properties->count = kept;
  return true;
}

/// Prepares a member's component for the document: entity properties and
/// a mesh's scene-capture source become member positions; every other row
/// is written as it is.
template <typename T>
bool prepare_member_component(const World &world, const PrefabMember *members,
                              std::size_t count, T *component) noexcept {
  if constexpr (std::is_same_v<T, ScriptPropertiesComponent>) {
    return to_member_positions(world, members, count, component);
  } else if constexpr (std::is_same_v<T, MeshComponent>) {
    const std::uint32_t source = component->sceneCaptureSourceId;
    component->sceneCaptureSourceId =
        member_position(world, members, count, source);
    if ((source != 0U) && (component->sceneCaptureSourceId == 0U)) {
      warn_dropped_reference("save_prefab", "mesh", "sceneCaptureSourceId");
    }
    return true;
  } else {
    static_cast<void>(world);
    static_cast<void>(members);
    static_cast<void>(count);
    static_cast<void>(component);
    return true;
  }
}

/// Turns `properties`' entity values from member positions into the
/// persistent ids of `members`, the instance just made; a position naming
/// no member is dropped with a Warning. True when it held any.
bool remap_to_instance(const World &world, const Entity *members,
                       std::size_t count,
                       ScriptPropertiesComponent *properties) noexcept {
  std::uint32_t kept = 0U;
  bool any = false;
  for (std::uint32_t i = 0U; i < properties->count; ++i) {
    ScriptPropertiesComponent::Override entry = properties->overrides[i];
    const bool reference = entry.value.type == math::ScriptPropertyType::Entity;
    any = any || reference;
    if (reference) {
      entry.value.entity = member_id(world, members, count, entry.value.entity);
    }
    if (reference && (entry.value.entity == 0U)) {
      warn_dropped_reference("instantiate_prefab", "entity property",
                             entry.name);
      continue;
    }
    properties->overrides[kept++] = entry;
  }
  properties->count = kept;
  return any;
}

/// Turns a mesh's scene-capture source from a member position into the
/// persistent id of that member of the instance.
void remap_capture_source(const World &world, const Entity *members,
                          std::size_t count, MeshComponent *mesh) noexcept {
  const std::uint32_t position = mesh->sceneCaptureSourceId;
  mesh->sceneCaptureSourceId = member_id(world, members, count, position);
  if ((position != 0U) && (mesh->sceneCaptureSourceId == 0U)) {
    warn_dropped_reference("instantiate_prefab", "mesh",
                           "sceneCaptureSourceId");
  }
}

/// Remaps the entity references of every member of the instance just made,
/// `members[0]` its root: its entity properties and its mesh's capture
/// source.
void to_instance_ids(World &world, const Entity *members,
                     std::size_t count) noexcept {
  for (std::size_t m = 0U; m < count; ++m) {
    ScriptPropertiesComponent properties{};
    if (world.get_script_properties(members[m], &properties) &&
        remap_to_instance(world, members, count, &properties)) {
      static_cast<void>(world.add_script_properties(members[m], properties));
    }
    MeshComponent *mesh = world.get_mesh_component_ptr(members[m]);
    if (mesh != nullptr) {
      remap_capture_source(world, members, count, mesh);
    }
  }
}

/// Writes every persistent component `entity` has as one components
/// object, in registry order, its entity properties as positions among
/// `members`.
bool write_member_components(
    core::JsonWriter &w, const World &world, Entity entity,
    const PrefabMember *members, std::size_t count,
    const ReflectedComponentDescriptors &descs) noexcept {
  w.write_key(kComponentsKey);
  w.begin_object();
  bool ok = true;
  const auto prepare = [&](auto *component) noexcept {
    return prepare_member_component(world, members, count, component);
  };
#define ENGINE_PREFAB_WRITE_ROW(Type, Key, GetFn, AddFn, RemoveFn)             \
  write_component_row<Type>(                                                   \
      w, Key, descs,                                                           \
      [&](Type *component) noexcept {                                          \
        return world.GetFn(entity, component);                                 \
      },                                                                       \
      prepare, &ok);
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
  if (!write_member_components(w, world, members[0].entity, members, count,
                               descs)) {
    return false;
  }
  if (count > 1U) {
    w.begin_array(kDescendantsKey);
    for (std::size_t i = 1U; i < count; ++i) {
      w.begin_object();
      w.write_uint(kParentKey, parent_index(world, members, count, members[i]));
      if (!write_member_components(w, world, members[i].entity, members, count,
                                   descs)) {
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
  // The mark a cook signs a prefab with is the asset packer's to read, so
  // it is not reported as a key nothing knows.
  core::JsonValue mark{};
  static_cast<void>(
      parser->get_object_field(*root, content::kCookedDocumentMarkKey, &mark));
  return true;
}

/// Writes the document of the prefab `entity` roots into `w`; false, with
/// the reason logged, when it cannot be one.
bool serialize_prefab(const World &world, Entity entity,
                      core::JsonWriter &w) noexcept {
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
  if (!write_prefab_document(w, world, members.get(), count, descs)) {
    log_prefab_error("save_prefab: JSON serialization failed");
    return false;
  }
  return true;
}

} // namespace

bool save_prefab(const World &world, Entity entity, const char *path) noexcept {
  if (!world.is_alive(entity) || (path == nullptr)) {
    log_prefab_error("save_prefab: invalid entity or null path");
    return false;
  }
  core::JsonWriter w{core::JsonLayout::Lines};
  if (!serialize_prefab(world, entity, w)) {
    return false;
  }
  if (!write_text_file(path, w.result(), w.result_size())) {
    log_prefab_error("save_prefab: failed to write file");
    return false;
  }
  return true;
}

bool save_prefab(const World &world, Entity entity,
                 std::unique_ptr<char[]> *outText,
                 std::size_t *outSize) noexcept {
  if (!world.is_alive(entity) || (outText == nullptr) || (outSize == nullptr)) {
    log_prefab_error("save_prefab: invalid entity or no output");
    return false;
  }
  core::JsonWriter w{core::JsonLayout::Lines};
  if (!serialize_prefab(world, entity, w)) {
    return false;
  }
  const std::size_t size = w.result_size();
  std::unique_ptr<char[]> text(new (std::nothrow) char[size + 1U]);
  if (text == nullptr) {
    log_prefab_error("save_prefab: out of memory for the prefab document");
    return false;
  }
  std::memcpy(text.get(), w.result(), size);
  text[size] = '\0';
  *outText = std::move(text);
  *outSize = size;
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
  to_instance_ids(world, members.get(), descendantCount + 1U);
  static_cast<void>(report_unread_document_keys(
      root, readTracker, "prefab", path, kPrefabLogChannel, nullptr));
  return members[0];
}

} // namespace engine::runtime
