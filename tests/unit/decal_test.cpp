// Pins the decal's rules (decal.h), its scene codec and the frame's decal
// list (scene_decals.h):
//
// - the World and the scene reader refuse a box with a side that is zero,
//   negative or not finite, and the reader's refusal leaves the World as
//   it was; a malformed material reference or layer mask is refused too;
// - a scene writes the layers only when they leave a layer out, and a
//   scene without them reads every layer;
// - the frame's list holds the decals whose material is loaded, placed by
//   their entity and sized by their box, coloured by their material, in
//   sort order and then entity order.

#include "../test_harness.h"

#include "engine/math/mat4.h"
#include "engine/renderer/asset_database.h"
#include "engine/runtime/decal.h"
#include "engine/runtime/scene_serializer.h"
#include "engine/runtime/world.h"
#include "scene_decals.h"

#include <cmath>
#include <cstring>
#include <memory>
#include <new>
#include <string>

namespace {

namespace rt = engine::runtime;
namespace rd = engine::renderer;
namespace m = engine::math;

engine::tests::TestContext g_tests;

rt::DecalComponent unit_decal() {
  rt::DecalComponent decal{};
  decal.size = m::Vec3(2.0F, 1.0F, 3.0F);
  return decal;
}

/// Scenes the reader refuses whole.
constexpr const char *kRefusedScenes[] = {
    "{\"version\":6,\"entities\":[{\"components\":{\"Decal\":"
    "{\"size\":[0,1,1]}}}]}",
    "{\"version\":6,\"entities\":[{\"components\":{\"Decal\":"
    "{\"size\":[1,-1,1]}}}]}",
    "{\"version\":6,\"entities\":[{\"components\":{\"Decal\":"
    "{\"material\":7}}}]}",
    "{\"version\":6,\"entities\":[{\"components\":{\"Decal\":"
    "{\"layers\":\"all\"}}}]}",
    "{\"version\":6,\"entities\":[{\"components\":{\"Decal\":"
    "{\"layers\":-1}}}]}",
};

void check_refusals() {
  std::unique_ptr<rt::World> world(new (std::nothrow) rt::World());
  const rt::Entity entity = world->create_scene_object();
  rt::DecalComponent bad = unit_decal();
  bad.size.x = 0.0F;
  g_tests.check(!world->add_decal(entity, bad), "the World refuses a flat box");
  bad = unit_decal();
  bad.size.z = -1.0F;
  g_tests.check(!world->add_decal(entity, bad),
                "the World refuses a negative side");
  bad = unit_decal();
  bad.size.y = NAN;
  g_tests.check(!world->add_decal(entity, bad),
                "the World refuses a non-finite side");
  g_tests.check(world->get_decal_ptr(entity) == nullptr,
                "a refused decal is not stored");
  for (const char *scene : kRefusedScenes) {
    std::unique_ptr<rt::World> loaded(new (std::nothrow) rt::World());
    const rt::Entity survivor = loaded->create_scene_object();
    g_tests.check(!rt::load_scene(*loaded, scene, std::strlen(scene)) &&
                      loaded->is_alive(survivor) &&
                      (loaded->alive_entity_count() == 1U),
                  "the reader refuses a malformed decal and keeps the World");
  }
}

/// The scene `world` saves; empty when it cannot be saved.
std::string saved(const rt::World &world) {
  std::unique_ptr<char[]> buffer;
  std::size_t size = 0U;
  return rt::save_scene(world, &buffer, &size) ? std::string(buffer.get(), size)
                                               : std::string();
}

void check_layers_wire() {
  std::unique_ptr<rt::World> world(new (std::nothrow) rt::World());
  const rt::Entity entity = world->create_scene_object();
  g_tests.check(world->add_decal(entity, unit_decal()), "a decal is added");
  const std::string all = saved(*world);
  g_tests.check(!all.empty() && (all.find("\"layers\"") == std::string::npos),
                "every layer writes no layers");
  rt::DecalComponent *decal = world->get_decal_ptr(entity);
  decal->layers = 0x5U;
  const std::string masked = saved(*world);
  std::unique_ptr<rt::World> reread(new (std::nothrow) rt::World());
  rt::DecalComponent back{};
  if (rt::load_scene(*reread, masked.data(), masked.size())) {
    reread->for_each<rt::DecalComponent>(
        [&](rt::Entity, const rt::DecalComponent &c) noexcept { back = c; });
  }
  g_tests.check((masked.find("\"layers\"") != std::string::npos) &&
                    (back.layers == 0x5U),
                "a mask leaving layers out is written and read back");
  const char *bare = "{\"version\":6,\"entities\":[{\"components\":"
                     "{\"Decal\":{\"size\":[1,2,3]}}}]}";
  std::unique_ptr<rt::World> loaded(new (std::nothrow) rt::World());
  rt::DecalComponent read{};
  bool found = false;
  if (rt::load_scene(*loaded, bare, std::strlen(bare))) {
    loaded->for_each<rt::DecalComponent>(
        [&](rt::Entity, const rt::DecalComponent &c) noexcept {
          read = c;
          found = true;
        });
  }
  g_tests.check(found && (read.layers == m::kRenderLayersAll) &&
                    (read.size.y == 2.0F),
                "a decal without layers covers every layer");
}

/// Composes the World's transforms, as a frame's transform phase does.
void propagate(rt::World &world) {
  world.begin_render_prep_phase();
  world.end_frame_phase();
}

/// A decal at `x` with `sortOrder` and `material`.
rt::Entity add_placed_decal(rt::World &world, float x, std::int32_t sortOrder,
                            std::uint64_t material) {
  rt::Transform transform{};
  transform.position = m::Vec3(x, 0.0F, 0.0F);
  const rt::Entity entity = world.create_scene_object(transform);
  rt::DecalComponent decal = unit_decal();
  decal.materialAssetId = material;
  decal.sortOrder = sortOrder;
  decal.layers = 0x3U;
  return world.add_decal(entity, decal) ? entity : rt::kInvalidEntity;
}

void check_list() {
  std::unique_ptr<rt::World> world(new (std::nothrow) rt::World());
  std::unique_ptr<rd::AssetDatabase> database(new (std::nothrow)
                                                  rd::AssetDatabase());
  world->end_frame_phase();
  constexpr std::uint64_t kLoaded = 41ULL;
  constexpr std::uint64_t kMissing = 42ULL;
  rd::Material material{};
  material.albedo = m::Vec3(0.25F, 0.5F, 0.75F);
  material.opacity = 0.5F;
  const bool registered = rd::register_material_asset(
      database.get(), kLoaded, "assets/decal.mat", material);
  // Created in this order: the late, high-order one first.
  const bool added =
      (add_placed_decal(*world, 3.0F, 1, kLoaded) != rt::kInvalidEntity) &&
      (add_placed_decal(*world, 1.0F, 0, kLoaded) != rt::kInvalidEntity) &&
      (add_placed_decal(*world, 2.0F, 0, kLoaded) != rt::kInvalidEntity) &&
      (add_placed_decal(*world, 9.0F, -5, kMissing) != rt::kInvalidEntity) &&
      (add_placed_decal(*world, 8.0F, -5, 0ULL) != rt::kInvalidEntity);
  propagate(*world);
  std::unique_ptr<rt::SceneDecals> decals(new (std::nothrow) rt::SceneDecals());
  decals->collect(*world, database.get(), 1.0F);
  const rd::DecalDrawList &list = decals->draw_list();
  g_tests.check(registered && added && (list.count == 3U),
                "the decals with a loaded material are listed");
  if (list.count != 3U) {
    return;
  }
  // Each box's centre is its entity's position; the list runs in sort
  // order, then entity order.
  g_tests.check((list.decals[0].boxToWorld.columns[3].x == 1.0F) &&
                    (list.decals[1].boxToWorld.columns[3].x == 2.0F) &&
                    (list.decals[2].boxToWorld.columns[3].x == 3.0F),
                "sort order, then entity order");
  const rd::DecalDraw &first = list.decals[0];
  g_tests.check((first.boxToWorld.columns[0].x == 2.0F) &&
                    (first.boxToWorld.columns[1].y == 1.0F) &&
                    (first.boxToWorld.columns[2].z == 3.0F),
                "the box is sized by the decal");
  const m::Vec3 corner =
      m::transform_point(first.worldToBox, m::Vec3(2.0F, 0.5F, 1.5F));
  g_tests.check((std::fabs(corner.x - 0.5F) <= 1e-6F) &&
                    (std::fabs(corner.y - 0.5F) <= 1e-6F) &&
                    (std::fabs(corner.z - 0.5F) <= 1e-6F),
                "the inverse maps the box's corner to the unit box's");
  g_tests.check((first.color.x == 0.25F) && (first.color.y == 0.5F) &&
                    (first.color.z == 0.75F) && (first.color.w == 0.5F) &&
                    (first.layers == 0x3U),
                "the material's colour and opacity, the decal's layers");
  decals->collect(*world, nullptr, 1.0F);
  g_tests.check(decals->draw_list().count == 0U, "no database lists nothing");
}

} // namespace

int main() {
  check_refusals();
  check_layers_wire();
  check_list();
  return g_tests.finish("decal");
}
