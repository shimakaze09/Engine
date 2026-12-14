// Host for engine_integration_asset_packer_model_prefab: instantiates the
// model prefab the packer cooked through the runtime's own
// instantiate_prefab and checks what it holds, so the test asserts the
// prefab an author places rather than the bytes of the file.
//
// Usage: asset_model_prefab_host <prefab> <source guid> <mode>, where mode
// is "y" (model_hierarchy.gltf cooked Y-up at scale 1), "z" (the same,
// cooked as Z-up at scale 0.5), "sections" (the same, Y-up with its
// primitives as sections) or "skinned" (character.gltf).

#include <cmath>
#include <cstdio>
#include <cstring>
#include <memory>
#include <new>

#include "engine/content/asset_identity.h"
#include "engine/runtime/prefab_serializer.h"
#include "engine/runtime/world.h"

namespace {

using engine::runtime::Entity;
using engine::runtime::kInvalidEntity;
using engine::runtime::World;

int g_failures = 0;

void check(bool condition, const char *what) {
  if (!condition) {
    std::fprintf(stderr, "FAIL: %s\n", what);
    ++g_failures;
  }
}

/// The one live entity named `name`, or kInvalidEntity.
Entity named(const World &world, const char *name) {
  Entity found = kInvalidEntity;
  std::size_t count = 0U;
  world.for_each_alive([&](Entity entity) noexcept {
    engine::runtime::NameComponent component{};
    if (world.get_name_component(entity, &component) &&
        (std::strcmp(component.name, name) == 0)) {
      found = entity;
      ++count;
    }
  });
  return (count == 1U) ? found : kInvalidEntity;
}

/// Whether `child` hangs directly under the entity named `parent`.
bool under(const World &world, const char *child, const char *parent) {
  engine::runtime::Transform transform{};
  const Entity entity = named(world, child);
  return (entity != kInvalidEntity) &&
         world.get_transform(entity, &transform) &&
         (world.find_entity_by_persistent_id(transform.parentId) ==
          named(world, parent));
}

engine::runtime::Transform transform_of(const World &world, const char *name) {
  engine::runtime::Transform transform{};
  static_cast<void>(world.get_transform(named(world, name), &transform));
  return transform;
}

bool vec_is(const engine::math::Vec3 &v, float x, float y, float z) {
  return (v.x == x) && (v.y == y) && (v.z == z);
}

/// A quaternion within 1e-6 of (x, y, z, w) per component, or of its
/// negation, the same rotation: the cook goes quaternion -> matrix ->
/// decompose, which rounds a 90-degree turn's sqrt(1/2) components in
/// their last bits and nothing more.
bool quat_near(const engine::math::Quat &q, float x, float y, float z,
               float w) {
  constexpr float kTolerance = 1.0e-6F;
  const float sign = ((q.w * w) + (q.x * x) + (q.y * y) + (q.z * z)) < 0.0F
                         ? -1.0F
                         : 1.0F;
  return (std::fabs((sign * q.x) - x) <= kTolerance) &&
         (std::fabs((sign * q.y) - y) <= kTolerance) &&
         (std::fabs((sign * q.z) - z) <= kTolerance) &&
         (std::fabs((sign * q.w) - w) <= kTolerance);
}

engine::runtime::MeshComponent mesh_of(const World &world, const char *name) {
  engine::runtime::MeshComponent mesh{};
  check(world.get_mesh_component(named(world, name), &mesh), name);
  return mesh;
}

std::size_t alive(const World &world) {
  std::size_t count = 0U;
  world.for_each_alive([&](Entity) noexcept { ++count; });
  return count;
}

void check_hierarchy(const World &world, const engine::core::AssetGuid &guid,
                     bool zUp) {
  check(alive(world) == 9U, "the root and eight members, nothing more");
  check(under(world, "Cart", "model_hierarchy") &&
            under(world, "Sign", "model_hierarchy") &&
            under(world, "Wheel", "Cart") && under(world, "Load", "Cart") &&
            under(world, "Pivot", "Cart") && under(world, "Crate_0", "Load") &&
            under(world, "Crate_1", "Load") && under(world, "Lamp", "Load"),
        "every node and primitive hangs where the glTF puts it");
  check(vec_is(transform_of(world, "Pivot").position, 0.0F,
               zUp ? -1.0F : 0.0F, zUp ? 0.0F : -2.0F),
        "a matrix node keeps its translation");
  if (!zUp) {
    check(vec_is(transform_of(world, "Cart").position, 0.0F, 1.0F, 0.0F) &&
              vec_is(transform_of(world, "Wheel").position, 1.0F, 0.0F, 0.0F) &&
              vec_is(transform_of(world, "Load").scale, 2.0F, 2.0F, 2.0F) &&
              vec_is(transform_of(world, "Lamp").scale, 1.0F, 2.0F, 3.0F),
          "translation and scale are the node's own");
    check(quat_near(transform_of(world, "Wheel").rotation, 0.0F, 0.0F,
                    0.70710678F, 0.70710678F),
          "rotation is the node's own");
  } else {
    // (x, y, z) -> (x, z, -y), translations at half scale; a scale is
    // permuted onto the rotated axes, and a turn about Z becomes one
    // about the axis Z maps to, +Y.
    check(vec_is(transform_of(world, "Cart").position, 0.0F, 0.0F, -0.5F) &&
              vec_is(transform_of(world, "Lamp").position, 0.0F, 1.5F, 0.0F) &&
              vec_is(transform_of(world, "Lamp").scale, 1.0F, 3.0F, 2.0F),
          "a Z-up node is turned Y-up and scaled as its mesh is");
    check(quat_near(transform_of(world, "Wheel").rotation, 0.0F,
                    0.70710678F, 0.0F, 0.70710678F),
          "a Z-up node's rotation turns about the converted axis");
  }
  const engine::core::AssetRef primary{
      guid, engine::content::asset_local_id("mesh")};
  check((mesh_of(world, "Wheel").meshRef == primary) &&
            (mesh_of(world, "Sign").meshRef == primary),
        "both nodes of the selected primitive's mesh name its cooked mesh");
  check(mesh_of(world, "Crate_0").meshRef ==
                engine::core::AssetRef{
                    guid, engine::content::asset_local_id("Crate_0.mesh")} &&
            mesh_of(world, "Crate_1").meshRef ==
                engine::core::AssetRef{
                    guid, engine::content::asset_local_id("Crate_1.mesh")},
        "each other primitive names its own sub-asset");
  const engine::runtime::MeshComponent red = mesh_of(world, "Wheel");
  const engine::runtime::MeshComponent wood = mesh_of(world, "Crate_0");
  const engine::runtime::MeshComponent glass = mesh_of(world, "Crate_1");
  check(vec_is(red.albedo, 1.0F, 0.0F, 0.0F) && (red.metallic == 0.25F) &&
            (red.roughness == 0.75F) && (red.opacity == 1.0F),
        "a primitive takes its material's factors");
  check(vec_is(wood.albedo, 0.5F, 0.25F, 0.125F) && (wood.opacity == 1.0F) &&
            (glass.opacity == 0.5F) && (glass.roughness == 0.125F),
        "only a blended material's alpha becomes opacity");
  engine::runtime::MeshComponent none{};
  check((named(world, "Cart") != kInvalidEntity) &&
            !world.get_mesh_component(named(world, "Cart"), &none),
        "a node without a mesh carries none");
}

/// The reference to the source's sub-asset `name`.
engine::core::AssetRef sub_asset(const engine::core::AssetGuid &guid,
                                 const char *name) {
  return engine::core::AssetRef{guid, engine::content::asset_local_id(name)};
}

/// model_hierarchy.gltf cooked Y-up under primitivesAsSections: the
/// crate mesh's two primitives are one mesh of sections on Load itself,
/// each section naming its glTF material's material sub-asset.
void check_sections(const World &world, const engine::core::AssetGuid &guid) {
  check(alive(world) == 7U, "the root and six nodes, no member per primitive");
  check(named(world, "Crate_0") == kInvalidEntity,
        "a primitive of a mesh of sections is not an entity");
  check(under(world, "Lamp", "Load") && under(world, "Load", "Cart"),
        "the nodes hang where the glTF puts them");
  const engine::runtime::MeshComponent crate = mesh_of(world, "Load");
  check(crate.meshRef == sub_asset(guid, "Crate.mesh"),
        "the node names its mesh of sections");
  check(vec_is(crate.albedo, 0.5F, 0.25F, 0.125F) && (crate.opacity == 1.0F),
        "it takes its first section's material's factors");
  check(crate.materialRef == sub_asset(guid, "Wood.mat"),
        "slot 0 names the first section's material sub-asset");
  engine::runtime::MaterialSlotsComponent slots{};
  check(world.get_material_slots(named(world, "Load"), &slots) &&
            (slots.materialRefs[0] == sub_asset(guid, "Glass.mat")) &&
            !engine::core::asset_ref_is_valid(slots.materialRefs[1]),
        "slot 1 names the second's, and no slot past the mesh's is set");
  const engine::runtime::MeshComponent wheel = mesh_of(world, "Wheel");
  check(wheel.meshRef == sub_asset(guid, "mesh"),
        "the selected mesh's node names the primary");
  check((wheel.materialRef == sub_asset(guid, "Red.mat")) &&
            !world.get_material_slots(named(world, "Wheel"), &slots),
        "a mesh of one section names its material and has no more slots");
}

void check_skinned(const World &world, const engine::core::AssetGuid &guid) {
  check(alive(world) == 2U, "the root and the skinned mesh node, no joints");
  check(under(world, "characterMesh", "character"),
        "the mesh node hangs under the root");
  check(named(world, "spine") == kInvalidEntity,
        "a skin joint is not an entity");
  check(mesh_of(world, "characterMesh").meshRef ==
            engine::core::AssetRef{guid, engine::content::asset_local_id("mesh")},
        "the skinned mesh node names the cooked mesh");
}

} // namespace

int main(int argc, char **argv) {
  if (argc != 4) {
    std::fprintf(stderr,
                 "usage: %s <prefab> <source guid> <y|z|skinned|sections>\n",
                 argv[0]);
    return 2;
  }
  engine::core::AssetGuid guid{};
  std::unique_ptr<World> world(new (std::nothrow) World());
  if ((world == nullptr) || !engine::content::parse_asset_guid(argv[2], &guid)) {
    return 3;
  }
  const Entity root = engine::runtime::instantiate_prefab(*world, argv[1]);
  check(root != kInvalidEntity, "the cooked prefab instantiates");
  if (root == kInvalidEntity) {
    return 1;
  }
  if (std::strcmp(argv[3], "skinned") == 0) {
    check_skinned(*world, guid);
  } else if (std::strcmp(argv[3], "sections") == 0) {
    check_sections(*world, guid);
  } else {
    check_hierarchy(*world, guid, std::strcmp(argv[3], "z") == 0);
  }
  return (g_failures == 0) ? 0 : 1;
}
