// Implements the model prefab cook declared in model_prefab.h: the glTF
// node hierarchy is built as entities in a scratch World and written by
// the runtime's own prefab writer, so the file is exactly what a prefab
// saved in the editor holds.

#include "model_prefab.h"

#include <algorithm>
#include <cstdio>
#include <memory>
#include <new>
#include <unordered_set>
#include <utility>

#include "engine/content/asset_sidecar.h"
#include "engine/math/mat4.h"
#include "engine/math/transform.h"
#include "engine/runtime/prefab_serializer.h"
#include "engine/runtime/world.h"

namespace engine::tools {
namespace {

using runtime::Entity;
using runtime::kInvalidEntity;
using runtime::World;

/// Exit codes for a prefab that cannot be built or written.
constexpr int kPrefabBuildFailed = 23;
constexpr int kPrefabWriteFailed = 24;

/// What building the prefab's members shares.
struct PrefabBuild final {
  const cgltf_data &data;
  const ModelPrefabCook &cook;
  World &world;
  core::AssetGuid guid{};
  /// The rotation taking the source's up axis to +Y.
  math::Mat4 axis{};
  std::unordered_set<const cgltf_node *> joints{};
};

/// The rotation the mesh cook applies to every vertex for `upAxis`:
/// Z-up maps (x, y, z) to (x, z, -y), X-up to (-y, x, z).
math::Mat4 up_axis_rotation(int upAxis) noexcept {
  math::Mat4 rotation{};
  if (upAxis == 2) {
    rotation.columns[1] = math::Vec4(0.0F, 0.0F, -1.0F, 0.0F);
    rotation.columns[2] = math::Vec4(0.0F, 1.0F, 0.0F, 0.0F);
  } else if (upAxis == 0) {
    rotation.columns[0] = math::Vec4(0.0F, 1.0F, 0.0F, 0.0F);
    rotation.columns[1] = math::Vec4(-1.0F, 0.0F, 0.0F, 0.0F);
  }
  return rotation;
}

/// The node's local transform in the cooked frame. Its mesh's vertices
/// were rotated by C and scaled by k in their own space, so the node
/// becomes C M C^T with its translation scaled by k, which puts every
/// converted vertex at k C times where it was. False for a transform no
/// TRS holds (sheared or singular).
bool node_transform(const PrefabBuild &build, const cgltf_node &node,
                    runtime::Transform *out) noexcept {
  cgltf_float local[16] = {};
  cgltf_node_transform_local(&node, local);
  math::Mat4 matrix{};
  for (int c = 0; c < 4; ++c) {
    matrix.columns[c] = math::Vec4(local[(c * 4) + 0], local[(c * 4) + 1],
                                   local[(c * 4) + 2], local[(c * 4) + 3]);
  }
  math::Mat4 converted = math::mul(math::mul(build.axis, matrix),
                                   math::transpose(build.axis));
  const float scale = build.cook.settings->scaleFactor;
  converted.columns[3].x *= scale;
  converted.columns[3].y *= scale;
  converted.columns[3].z *= scale;
  return math::decompose_trs(converted, &out->position, &out->rotation,
                             &out->scale);
}

/// Whether `name` fits an entity name whole.
bool name_fits(const std::string &name) noexcept {
  return name.size() <= runtime::NameComponent::kMaxNameLength;
}

/// Creates a member named `name` (which fits) under `parent` at `local`.
Entity add_member(World &world, Entity parent, const char *name,
                  const runtime::Transform &local) noexcept {
  runtime::Transform transform = local;
  transform.parentId = (parent != kInvalidEntity)
                           ? world.persistent_id(parent)
                           : core::kInvalidPersistentId;
  const Entity entity = world.create_scene_object(transform);
  runtime::NameComponent component{};
  std::snprintf(component.name, sizeof(component.name), "%s", name);
  if ((entity == kInvalidEntity) ||
      !world.add_name_component(entity, component)) {
    std::fprintf(stderr, "error: model prefab: cannot create '%s'\n", name);
    return kInvalidEntity;
  }
  return entity;
}

/// The node's name, or "node<index>" when it has none or one longer than
/// an entity name holds: a name is looked up by scripts, so it is never
/// cut short.
std::string node_name(const cgltf_data &data, const cgltf_node &node) {
  const std::size_t index = static_cast<std::size_t>(&node - data.nodes);
  const bool named = (node.name != nullptr) && (node.name[0] != '\0');
  if (named && name_fits(node.name)) {
    return node.name;
  }
  if (named) {
    std::fprintf(stderr,
                 "warning: model prefab: node %zu's name is longer than an "
                 "entity name holds; it is named node%zu instead\n",
                 index, index);
  }
  return "node" + std::to_string(index);
}

/// The primitive's glTF material as the mesh's surface: base colour,
/// metallic and roughness, and alpha only when the material blends.
void apply_material(const cgltf_primitive &primitive,
                    runtime::MeshComponent *out) noexcept {
  const cgltf_material *material = primitive.material;
  if ((material == nullptr) || !material->has_pbr_metallic_roughness) {
    return;
  }
  const cgltf_pbr_metallic_roughness &pbr = material->pbr_metallic_roughness;
  out->albedo = math::Vec3(pbr.base_color_factor[0], pbr.base_color_factor[1],
                           pbr.base_color_factor[2]);
  out->metallic = pbr.metallic_factor;
  out->roughness = pbr.roughness_factor;
  out->opacity = (material->alpha_mode == cgltf_alpha_mode_blend)
                     ? pbr.base_color_factor[3]
                     : 1.0F;
}

/// Matches any primitive of a mesh in primitive_mesh.
constexpr std::size_t kAnyPrimitive = ~std::size_t{0};

/// The mesh component naming the cooked file of mesh `m`'s primitive `p`
/// (the first cooked, for kAnyPrimitive) with that primitive's material;
/// false when no such primitive was cooked.
bool primitive_mesh(const PrefabBuild &build, std::size_t m, std::size_t p,
                    runtime::MeshComponent *out) {
  for (const CookedPrimitive &cooked : *build.cook.primitives) {
    std::uint64_t localId = 0ULL;
    if ((cooked.mesh == m) &&
        ((p == kAnyPrimitive) || (cooked.primitive == p)) &&
        cooked_output_local_id(build.cook.outputsStem, cooked.path, &localId)) {
      out->meshRef = core::AssetRef{build.guid, localId};
      apply_material(build.data.meshes[m].primitives[cooked.primitive], out);
      return true;
    }
  }
  return false;
}

/// The reference to glTF `material`'s material sub-asset, or to the asset
/// that has its place, or a nil one when none was cooked for it.
core::AssetRef material_ref(const PrefabBuild &build,
                            const cgltf_material *material) {
  if ((build.cook.materials == nullptr) || (material == nullptr)) {
    return core::AssetRef{};
  }
  for (const CookedMaterial &cooked : *build.cook.materials) {
    std::uint64_t localId = 0ULL;
    if (cooked.material != material) {
      continue;
    }
    if (cooked.ownRef.has_value()) {
      return *cooked.ownRef;
    }
    if (cooked_output_local_id(build.cook.outputsStem, cooked.path, &localId)) {
      return core::AssetRef{build.guid, localId};
    }
  }
  return core::AssetRef{};
}

/// Adds `component`, naming mesh `m`'s cooked file, to `entity` with each
/// section's material sub-asset: slot 0's on the component and the rest
/// in a Material Slots component, added when the mesh has more than one
/// slot. Slots number the distinct materials of the mesh's cooked
/// primitives as they first appear, as the cook numbered them; a slot
/// whose material was not cooked stays empty and draws with slot 0's.
bool add_mesh_with_slots(PrefabBuild &build, std::size_t m, Entity entity,
                         runtime::MeshComponent component) {
  std::vector<const cgltf_material *> slots{};
  for (const CookedPrimitive &cooked : *build.cook.primitives) {
    if (cooked.mesh != m) {
      continue;
    }
    const cgltf_material *material =
        build.data.meshes[m].primitives[cooked.primitive].material;
    if (std::find(slots.begin(), slots.end(), material) == slots.end()) {
      slots.push_back(material);
    }
  }
  if (!slots.empty()) {
    component.materialRef = material_ref(build, slots[0]);
  }
  if (!build.world.add_mesh_component(entity, component)) {
    return false;
  }
  if (slots.size() <= 1U) {
    return true;
  }
  runtime::MaterialSlotsComponent extra{};
  for (std::size_t k = 1U;
       (k < slots.size()) && (k <= runtime::MaterialSlotsComponent::kSlots);
       ++k) {
    extra.materialRefs[k - 1U] = material_ref(build, slots[k]);
  }
  return build.world.add_material_slots(entity, extra);
}

/// Gives `entity` its node's mesh: one cooked mesh on the entity itself
/// (the mesh's only primitive, or under primitivesAsSections its mesh of
/// sections, with its first section's material factors and each section's
/// material sub-asset), or one child per cooked primitive when the mesh
/// has several.
bool add_node_meshes(PrefabBuild &build, const cgltf_node &node,
                     Entity entity) {
  if (node.mesh == nullptr) {
    return true;
  }
  const std::size_t m = static_cast<std::size_t>(node.mesh - build.data.meshes);
  const cgltf_mesh &mesh = *node.mesh;
  if ((mesh.primitives_count == 1U) ||
      build.cook.settings->primitivesAsSections) {
    runtime::MeshComponent component{};
    return !primitive_mesh(build, m, kAnyPrimitive, &component) ||
           add_mesh_with_slots(build, m, entity, component);
  }
  const std::string meshName = ((mesh.name != nullptr) && (mesh.name[0] != '\0'))
                                   ? std::string(mesh.name)
                                   : "mesh" + std::to_string(m);
  for (std::size_t p = 0U; p < mesh.primitives_count; ++p) {
    runtime::MeshComponent component{};
    if (!primitive_mesh(build, m, p, &component)) {
      continue;
    }
    const std::string suffix = "_" + std::to_string(p);
    const std::string name = name_fits(meshName + suffix)
                                 ? (meshName + suffix)
                                 : ("mesh" + std::to_string(m) + suffix);
    const Entity part =
        add_member(build.world, entity, name.c_str(), runtime::Transform{});
    if ((part == kInvalidEntity) ||
        !build.world.add_mesh_component(part, component)) {
      return false;
    }
  }
  return true;
}

/// One node waiting to be made, and the member it goes under.
struct PendingNode final {
  const cgltf_node *node = nullptr;
  Entity parent = kInvalidEntity;
};

/// The nodes the prefab starts from: the default scene's roots, else the
/// first scene's, else every node without a parent.
std::vector<const cgltf_node *> scene_roots(const cgltf_data &data) {
  const cgltf_scene *scene = (data.scene != nullptr) ? data.scene
                             : (data.scenes_count > 0U) ? &data.scenes[0]
                                                        : nullptr;
  std::vector<const cgltf_node *> roots{};
  if (scene != nullptr) {
    roots.assign(scene->nodes, scene->nodes + scene->nodes_count);
    return roots;
  }
  for (cgltf_size i = 0U; i < data.nodes_count; ++i) {
    if (data.nodes[i].parent == nullptr) {
      roots.push_back(&data.nodes[i]);
    }
  }
  return roots;
}

/// Makes every node under `root`, depth first in document order, skipping
/// skin joints and what hangs under them.
bool add_nodes(PrefabBuild &build, Entity root) {
  const std::vector<const cgltf_node *> roots = scene_roots(build.data);
  std::vector<PendingNode> pending{};
  for (auto it = roots.rbegin(); it != roots.rend(); ++it) {
    pending.push_back(PendingNode{*it, root});
  }
  while (!pending.empty()) {
    const PendingNode next = pending.back();
    pending.pop_back();
    const cgltf_node &node = *next.node;
    if (build.joints.count(&node) != 0U) {
      continue;
    }
    runtime::Transform local{};
    if (!node_transform(build, node, &local)) {
      std::fprintf(stderr,
                   "warning: model prefab: node %zu's transform is sheared "
                   "or singular; it is placed at its parent's origin\n",
                   static_cast<std::size_t>(&node - build.data.nodes));
      local = runtime::Transform{};
    }
    const Entity entity = add_member(
        build.world, next.parent, node_name(build.data, node).c_str(), local);
    if ((entity == kInvalidEntity) || !add_node_meshes(build, node, entity)) {
      return false;
    }
    for (cgltf_size c = node.children_count; c > 0U; --c) {
      pending.push_back(PendingNode{node.children[c - 1U], entity});
    }
  }
  return true;
}

} // namespace

int cook_model_prefab(const cgltf_data &data, const ModelPrefabCook &cook,
                      DocumentWriter *documents) {
  content::AssetSidecar sidecar{};
  if (content::read_asset_sidecar(cook.inputPath, &sidecar) !=
      content::SidecarReadResult::Ok) {
    std::fprintf(stderr,
                 "warning: no model prefab: %s has no .meta identity to "
                 "name its meshes by\n",
                 cook.inputPath);
    return 0;
  }
  const std::unique_ptr<World> world(new (std::nothrow) World());
  if (world == nullptr) {
    std::fprintf(stderr, "error: model prefab: out of memory\n");
    return kPrefabBuildFailed;
  }
  PrefabBuild build{data, cook, *world};
  build.guid = sidecar.guid;
  build.axis = up_axis_rotation(cook.settings->upAxis);
  for (cgltf_size s = 0U; s < data.skins_count; ++s) {
    for (cgltf_size j = 0U; j < data.skins[s].joints_count; ++j) {
      build.joints.insert(data.skins[s].joints[j]);
    }
  }
  const std::string rootName =
      name_fits(cook.rootName) ? cook.rootName : std::string("model");
  const Entity root = add_member(*world, kInvalidEntity, rootName.c_str(),
                                 runtime::Transform{});
  std::unique_ptr<char[]> text{};
  std::size_t size = 0U;
  if ((root == kInvalidEntity) || !add_nodes(build, root) ||
      !runtime::save_prefab(*world, root, &text, &size)) {
    return kPrefabBuildFailed;
  }
  const DocumentOutcome outcome =
      documents->add(cook.prefabPath, text.get(), size, kPrefabWriteFailed);
  if (outcome == DocumentOutcome::Failed) {
    return kPrefabWriteFailed;
  }
  if (outcome == DocumentOutcome::Cooked) {
    std::printf("cooked model prefab: %s\n", cook.prefabPath.c_str());
  }
  return 0;
}

} // namespace engine::tools
