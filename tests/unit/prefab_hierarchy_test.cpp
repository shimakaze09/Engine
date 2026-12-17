// Verifies that a prefab holds an entity's whole transform subtree: a save
// writes the root and its descendants, parents first, an instance rebuilds
// the hierarchy under fresh persistent ids, and a descendants array of any
// other shape is refused with nothing left in the World. A mesh's
// scene-capture source naming a member names the instance's own member,
// and one naming an entity outside the prefab is left empty (#1544).

#include <cstddef>
#include <cstdint>
#include <cstdio>
#include <cstring>
#include <memory>
#include <new>
#include <string>

#include "engine/core/logging.h"
#include "engine/runtime/prefab_serializer.h"
#include "engine/runtime/world.h"

namespace {

using engine::runtime::Entity;
using engine::runtime::kInvalidEntity;
using engine::runtime::Transform;
using engine::runtime::World;

constexpr const char *kPrefabPath = "prefab_hierarchy_test.prefab";
constexpr const char *kResavePath = "prefab_hierarchy_test_resave.prefab";

void remove_files() noexcept {
  static_cast<void>(std::remove(kPrefabPath));
  static_cast<void>(std::remove(kResavePath));
}

bool write_text(const char *path, const char *text) noexcept {
  FILE *file = nullptr;
#ifdef _WIN32
  if (fopen_s(&file, path, "wb") != 0) {
    file = nullptr;
  }
#else
  file = std::fopen(path, "wb");
#endif
  if (file == nullptr) {
    return false;
  }
  const std::size_t size = std::strlen(text);
  const bool ok = std::fwrite(text, 1U, size, file) == size;
  return (std::fclose(file) == 0) && ok;
}

std::string read_text(const char *path) {
  std::string text;
  FILE *file = nullptr;
#ifdef _WIN32
  if (fopen_s(&file, path, "rb") != 0) {
    file = nullptr;
  }
#else
  file = std::fopen(path, "rb");
#endif
  if (file == nullptr) {
    return text;
  }
  char buffer[4096];
  std::size_t got = 0U;
  while ((got = std::fread(buffer, 1U, sizeof(buffer), file)) > 0U) {
    text.append(buffer, got);
  }
  std::fclose(file);
  return text;
}

/// Creates a named scene object at `position` under `parent` (none when
/// kInvalidEntity).
Entity make_member(World &world, const char *name, float x, float y, float z,
                   Entity parent) noexcept {
  const Entity entity = world.create_scene_object();
  Transform transform{};
  if ((entity == kInvalidEntity) || !world.get_transform(entity, &transform)) {
    return kInvalidEntity;
  }
  transform.position = engine::math::Vec3(x, y, z);
  transform.parentId = (parent != kInvalidEntity)
                           ? world.persistent_id(parent)
                           : engine::core::kInvalidPersistentId;
  engine::runtime::NameComponent component{};
  std::snprintf(component.name, sizeof(component.name), "%s", name);
  if (!world.add_transform(entity, transform) ||
      !world.add_name_component(entity, component)) {
    return kInvalidEntity;
  }
  return entity;
}

/// The live entity named `name` whose parent is `parent`, or
/// kInvalidEntity when there is not exactly one.
Entity find_child(const World &world, Entity parent,
                  const char *name) noexcept {
  const engine::core::PersistentId parentId = world.persistent_id(parent);
  Entity found = kInvalidEntity;
  std::size_t matches = 0U;
  world.for_each_alive([&](Entity entity) noexcept {
    Transform transform{};
    engine::runtime::NameComponent component{};
    if (world.get_transform(entity, &transform) &&
        (transform.parentId == parentId) &&
        world.get_name_component(entity, &component) &&
        (std::strcmp(component.name, name) == 0)) {
      found = entity;
      ++matches;
    }
  });
  return (matches == 1U) ? found : kInvalidEntity;
}

bool position_is(const World &world, Entity entity, float x, float y,
                 float z) noexcept {
  Transform transform{};
  return world.get_transform(entity, &transform) &&
         (transform.position.x == x) && (transform.position.y == y) &&
         (transform.position.z == z);
}

/// The source hierarchy: Root with children A (1,0,0) and B (0,0,3), A
/// with child A1 (0,2,0); plus an unrelated root the save must leave out.
struct Source final {
  Entity root = kInvalidEntity;
  Entity a = kInvalidEntity;
  Entity a1 = kInvalidEntity;
  Entity b = kInvalidEntity;
};

bool make_source(World &world, Source *source) noexcept {
  source->root = make_member(world, "Root", 5.0F, 0.0F, 0.0F, kInvalidEntity);
  source->a = make_member(world, "A", 1.0F, 0.0F, 0.0F, source->root);
  source->b = make_member(world, "B", 0.0F, 0.0F, 3.0F, source->root);
  source->a1 = make_member(world, "A1", 0.0F, 2.0F, 0.0F, source->a);
  const Entity other =
      make_member(world, "Other", 9.0F, 9.0F, 9.0F, kInvalidEntity);
  return (source->root != kInvalidEntity) && (source->a != kInvalidEntity) &&
         (source->b != kInvalidEntity) && (source->a1 != kInvalidEntity) &&
         (other != kInvalidEntity);
}

/// Checks that `root` carries the source hierarchy's shape and values.
bool has_source_shape(const World &world, Entity root) noexcept {
  const Entity a = find_child(world, root, "A");
  const Entity b = find_child(world, root, "B");
  const Entity a1 =
      (a != kInvalidEntity) ? find_child(world, a, "A1") : kInvalidEntity;
  Transform rootTransform{};
  return world.get_transform(root, &rootTransform) &&
         (rootTransform.parentId == engine::core::kInvalidPersistentId) &&
         position_is(world, root, 5.0F, 0.0F, 0.0F) &&
         (a1 != kInvalidEntity) && (b != kInvalidEntity) &&
         position_is(world, a, 1.0F, 0.0F, 0.0F) &&
         position_is(world, b, 0.0F, 0.0F, 3.0F) &&
         position_is(world, a1, 0.0F, 2.0F, 0.0F);
}

/// A parent saves with its whole subtree and nothing else, and an
/// instance rebuilds it under fresh persistent ids. This replaces the
/// refusal a parent met while the format held one entity.
int verify_hierarchy_round_trip() {
  std::unique_ptr<World> world(new (std::nothrow) World());
  Source source{};
  if ((world == nullptr) || !make_source(*world, &source)) {
    return 100;
  }
  remove_files();
  if (!engine::runtime::save_prefab(*world, source.root, kPrefabPath)) {
    return 101;
  }
  const std::string text = read_text(kPrefabPath);
  if ((text.find("\"descendants\"") == std::string::npos) ||
      (text.find("Other") != std::string::npos)) {
    return 102;
  }
  const std::size_t before = world->alive_entity_count();
  const Entity instance =
      engine::runtime::instantiate_prefab(*world, kPrefabPath);
  if ((instance == kInvalidEntity) ||
      (world->alive_entity_count() != before + 4U)) {
    return 103;
  }
  if (!has_source_shape(*world, instance)) {
    return 104;
  }
  // Fresh ids: the source keeps its own, and its children are untouched.
  if ((world->persistent_id(instance) == world->persistent_id(source.root)) ||
      (find_child(*world, source.root, "A") != source.a)) {
    return 105;
  }
  // A leaf holds no descendants, so it saves as the one-entity file it
  // always was.
  if (!engine::runtime::save_prefab(*world, source.a1, kResavePath) ||
      (read_text(kResavePath).find("descendants") != std::string::npos)) {
    return 106;
  }
  remove_files();
  return 0;
}

/// Saving an instance writes the same bytes as saving its source: member
/// order is parents first, then entity order, never the source's ids.
int verify_hierarchy_save_is_byte_identical() {
  std::unique_ptr<World> world(new (std::nothrow) World());
  Source source{};
  if ((world == nullptr) || !make_source(*world, &source)) {
    return 200;
  }
  remove_files();
  if (!engine::runtime::save_prefab(*world, source.root, kPrefabPath)) {
    return 201;
  }
  std::unique_ptr<World> target(new (std::nothrow) World());
  const Entity instance =
      (target != nullptr)
          ? engine::runtime::instantiate_prefab(*target, kPrefabPath)
          : kInvalidEntity;
  if ((instance == kInvalidEntity) ||
      !engine::runtime::save_prefab(*target, instance, kResavePath)) {
    return 202;
  }
  const std::string first = read_text(kPrefabPath);
  if (first.empty() || (first != read_text(kResavePath))) {
    return 203;
  }
  remove_files();
  return 0;
}

/// Every descendants shape but the one the format defines is refused, and
/// a refused document leaves the World exactly as it was.
int verify_malformed_descendants_refused() {
  constexpr const char *kHead =
      "{\"version\":6,\"components\":{\"Transform\":{}},\"descendants\":";
  const char *const kShapes[] = {
      "{}",
      "[1]",
      "[{\"components\":{\"Transform\":{}}}]",
      "[{\"parent\":-1,\"components\":{\"Transform\":{}}}]",
      "[{\"parent\":\"0\",\"components\":{\"Transform\":{}}}]",
      "[{\"parent\":1,\"components\":{\"Transform\":{}}}]",
      "[{\"parent\":0,\"components\":{\"Transform\":{}}},"
      "{\"parent\":3,\"components\":{\"Transform\":{}}}]",
      "[{\"parent\":0}]",
      "[{\"parent\":0,\"components\":[]}]",
      "[{\"parent\":0,\"components\":{\"NameComponent\":{\"name\":\"x\"}}}]",
      // The second member's Transform will not decode: the first, already
      // made, is taken back with the root.
      "[{\"parent\":0,\"components\":{\"Transform\":{}}},"
      "{\"parent\":1,\"components\":{\"Transform\":{\"position\":\"up\"}}}]",
  };
  std::unique_ptr<World> world(new (std::nothrow) World());
  if (world == nullptr) {
    return 300;
  }
  int code = 301;
  for (const char *shape : kShapes) {
    const std::string document = std::string(kHead) + shape + "}";
    if (!write_text(kPrefabPath, document.c_str())) {
      return 350;
    }
    const std::size_t before = world->alive_entity_count();
    if ((engine::runtime::instantiate_prefab(*world, kPrefabPath) !=
         kInvalidEntity) ||
        (world->alive_entity_count() != before)) {
      std::fprintf(stderr, "descendants shape accepted: %s\n", shape);
      return code;
    }
    ++code;
  }
  remove_files();
  return 0;
}

/// Unknown-key warnings on the prefab channel naming the misspelt key
/// inside the first descendant, and any other.
int g_descendantKeyWarnings = 0;
int g_otherKeyWarnings = 0;

void note_unknown_key(engine::core::LogLevel level, const char *channel,
                      const char *message, void * /*userData*/) noexcept {
  if ((level != engine::core::LogLevel::Warning) || (channel == nullptr) ||
      (message == nullptr) || (std::strcmp(channel, "prefab") != 0) ||
      (std::strstr(message, "is not read by this build") == nullptr)) {
    return;
  }
  if (std::strstr(message, "key 'descendants[0].components.Transfrom'") !=
      nullptr) {
    ++g_descendantKeyWarnings;
  } else {
    ++g_otherKeyWarnings;
  }
}

/// A key no reader looks up inside a descendant still instantiates, and is
/// reported once by its path, as a root-level one is.
int verify_unknown_descendant_key_reported() {
  constexpr const char *kTypo =
      "{\"version\":6,\"components\":{\"Transform\":{}},\"descendants\":["
      "{\"parent\":0,\"components\":{\"Transform\":{},"
      "\"Transfrom\":{\"position\":[1,2,3]}}}]}";
  std::unique_ptr<World> world(new (std::nothrow) World());
  if ((world == nullptr) || !write_text(kPrefabPath, kTypo) ||
      !engine::core::initialize_logging() ||
      !engine::core::log_register_sink(&note_unknown_key, nullptr)) {
    return 400;
  }
  g_descendantKeyWarnings = 0;
  g_otherKeyWarnings = 0;
  const std::size_t before = world->alive_entity_count();
  const Entity instance =
      engine::runtime::instantiate_prefab(*world, kPrefabPath);
  engine::core::log_unregister_sink(&note_unknown_key, nullptr);
  engine::core::shutdown_logging();
  remove_files();
  if ((instance == kInvalidEntity) ||
      (world->alive_entity_count() != before + 2U)) {
    return 401;
  }
  if ((g_descendantKeyWarnings != 1) || (g_otherKeyWarnings != 0)) {
    return 402;
  }
  return 0;
}

} // namespace

std::uint32_t capture_source(const World &world, Entity entity) noexcept {
  engine::runtime::MeshComponent mesh{};
  return world.get_mesh_component(entity, &mesh) ? mesh.sceneCaptureSourceId
                                                 : 0U;
}

/// A monitor whose screen shows its own camera, and a poster showing a
/// camera outside it: each instance's screen shows that instance's camera,
/// and the poster shows none. On base the screen of every instance showed
/// the source camera, and the poster the outsider, by their source ids.
int verify_capture_source_remapped() {
  std::unique_ptr<World> world(new (std::nothrow) World());
  if (world == nullptr) {
    return 400;
  }
  const Entity root = world->create_scene_object();
  Transform local{};
  local.parentId = world->persistent_id(root);
  const Entity camera = world->create_scene_object(local);
  const Entity screen = world->create_scene_object(local);
  const Entity poster = world->create_scene_object(local);
  const Entity outsider = world->create_scene_object();
  engine::runtime::MeshComponent inside{};
  inside.sceneCaptureSourceId = world->persistent_id(camera);
  engine::runtime::MeshComponent outside{};
  outside.sceneCaptureSourceId = world->persistent_id(outsider);
  if ((camera == kInvalidEntity) || (outsider == kInvalidEntity) ||
      !world->add_mesh_component(screen, inside) ||
      !world->add_mesh_component(poster, outside)) {
    return 401;
  }
  remove_files();
  if (!engine::runtime::save_prefab(*world, root, kPrefabPath)) {
    return 402;
  }
  for (int placed = 0; placed < 2; ++placed) {
    const Entity instance =
        engine::runtime::instantiate_prefab(*world, kPrefabPath);
    if (instance == kInvalidEntity) {
      return 403;
    }
    // Members are rebuilt in the source's order: camera, screen, poster.
    Entity members[3] = {kInvalidEntity, kInvalidEntity, kInvalidEntity};
    std::size_t found = 0U;
    world->for_each_alive([&](Entity entity) noexcept {
      Transform transform{};
      if ((found < 3U) && world->get_transform(entity, &transform) &&
          (transform.parentId == world->persistent_id(instance))) {
        members[found++] = entity;
      }
    });
    if (found != 3U) {
      return 404;
    }
    if (capture_source(*world, members[1]) !=
        world->persistent_id(members[0])) {
      return 405;
    }
    if (capture_source(*world, members[2]) != 0U) {
      return 406;
    }
  }
  remove_files();
  return 0;
}

int main() {
  using Check = int (*)();
  const Check checks[] = {
      &verify_hierarchy_round_trip,
      &verify_hierarchy_save_is_byte_identical,
      &verify_malformed_descendants_refused,
      &verify_unknown_descendant_key_reported,
      &verify_capture_source_remapped,
  };
  for (const Check check : checks) {
    const int result = check();
    if (result != 0) {
      std::fprintf(stderr, "prefab hierarchy check failed: %d\n", result);
      remove_files();
      return 1;
    }
  }
  return 0;
}
