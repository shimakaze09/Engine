// Pins a Mesh Scatter's rules, instances and scene codec (mesh_scatter.h):
//
// - the World and the scene reader refuse a count past
//   kMaxMeshScatterInstances, a negative or non-finite box side, and a
//   scale range that is not finite or 0 < minScale <= maxScale; the
//   reader's refusal leaves the World as it was, and a malformed
//   reference or layer mask is refused too;
// - an instance is a function of the seed and its index alone: the same
//   on every call, inside the box and the scale range, unmoved by
//   turning yaw off or changing the scale range, and different for
//   another seed;
// - a scene writes the layers only when they are not the default, and
//   reports a scatter whose mesh or material the catalog does not hold.

#include "../test_harness.h"

#include "engine/content/asset_catalog.h"
#include "engine/core/validation_report.h"
#include "engine/runtime/mesh_scatter.h"
#include "engine/runtime/scene_serializer.h"
#include "engine/runtime/world.h"

#include <cmath>
#include <cstring>
#include <memory>
#include <new>
#include <string>

namespace {

namespace rt = engine::runtime;
namespace m = engine::math;

engine::tests::TestContext g_tests;

/// Scenes the reader refuses whole.
constexpr const char *kRefusedScenes[] = {
    "{\"version\":6,\"entities\":[{\"components\":{\"MeshScatter\":"
    "{\"count\":1048577}}}]}",
    "{\"version\":6,\"entities\":[{\"components\":{\"MeshScatter\":"
    "{\"size\":[1,-1,1]}}}]}",
    "{\"version\":6,\"entities\":[{\"components\":{\"MeshScatter\":"
    "{\"minScale\":0}}}]}",
    "{\"version\":6,\"entities\":[{\"components\":{\"MeshScatter\":"
    "{\"minScale\":3,\"maxScale\":2}}}]}",
    "{\"version\":6,\"entities\":[{\"components\":{\"MeshScatter\":"
    "{\"mesh\":7}}}]}",
    "{\"version\":6,\"entities\":[{\"components\":{\"MeshScatter\":"
    "{\"layers\":\"all\"}}}]}",
};

void check_refusals() {
  std::unique_ptr<rt::World> world(new (std::nothrow) rt::World());
  const rt::Entity entity = world->create_scene_object();
  rt::MeshScatterComponent bad{};
  bad.count = rt::kMaxMeshScatterInstances + 1U;
  g_tests.check(!world->add_mesh_scatter(entity, bad),
                "the World refuses a count past the cap");
  bad = rt::MeshScatterComponent{};
  bad.size.x = NAN;
  g_tests.check(!world->add_mesh_scatter(entity, bad),
                "the World refuses a non-finite box");
  bad = rt::MeshScatterComponent{};
  bad.minScale = 2.0F;
  bad.maxScale = 1.0F;
  g_tests.check(!world->add_mesh_scatter(entity, bad),
                "the World refuses an inverted scale range");
  bad = rt::MeshScatterComponent{};
  bad.count = rt::kMaxMeshScatterInstances;
  bad.size = m::Vec3(0.0F, 0.0F, 0.0F);
  g_tests.check(world->add_mesh_scatter(entity, bad),
                "the cap itself and a point-sized box are kept");
  for (const char *scene : kRefusedScenes) {
    std::unique_ptr<rt::World> loaded(new (std::nothrow) rt::World());
    const rt::Entity survivor = loaded->create_scene_object();
    g_tests.check(!rt::load_scene(*loaded, scene, std::strlen(scene)) &&
                      loaded->is_alive(survivor) &&
                      (loaded->alive_entity_count() == 1U),
                  "the reader refuses a malformed scatter and keeps the World");
  }
}

bool same(const rt::MeshScatterInstance &a,
          const rt::MeshScatterInstance &b) noexcept {
  return (a.position.x == b.position.x) && (a.position.y == b.position.y) &&
         (a.position.z == b.position.z) && (a.yaw == b.yaw) &&
         (a.scale == b.scale);
}

void check_instances() {
  rt::MeshScatterComponent scatter{};
  scatter.size = m::Vec3(8.0F, 2.0F, 6.0F);
  scatter.minScale = 0.5F;
  scatter.maxScale = 1.5F;
  scatter.seed = 42U;
  bool inside = true;
  bool spread = false;
  for (std::uint32_t i = 0U; i < 4096U; ++i) {
    const rt::MeshScatterInstance a = rt::mesh_scatter_instance(scatter, i);
    inside = inside && (std::fabs(a.position.x) <= 4.0F) &&
             (std::fabs(a.position.y) <= 1.0F) &&
             (std::fabs(a.position.z) <= 3.0F) && (a.scale >= 0.5F) &&
             (a.scale < 1.5F) && (a.yaw >= 0.0F) && (a.yaw < 6.2832F) &&
             same(a, rt::mesh_scatter_instance(scatter, i));
    spread = spread || (a.position.x > 3.0F);
  }
  g_tests.check(inside && spread,
                "instances repeat, fill the box and keep the scale range");
  rt::MeshScatterComponent flat = scatter;
  flat.randomYaw = false;
  flat.minScale = 1.0F;
  flat.maxScale = 1.0F;
  const rt::MeshScatterInstance turned = rt::mesh_scatter_instance(scatter, 7U);
  const rt::MeshScatterInstance still = rt::mesh_scatter_instance(flat, 7U);
  g_tests.check((still.position.x == turned.position.x) &&
                    (still.position.z == turned.position.z) &&
                    (still.yaw == 0.0F) && (still.scale == 1.0F),
                "yaw off and a fixed scale move no instance");
  rt::MeshScatterComponent other = scatter;
  other.seed = 43U;
  g_tests.check(!same(rt::mesh_scatter_instance(other, 7U), turned),
                "another seed places the instance elsewhere");
}

/// The scene `world` saves; empty when it cannot be saved.
std::string saved(const rt::World &world) {
  std::unique_ptr<char[]> buffer;
  std::size_t size = 0U;
  return rt::save_scene(world, &buffer, &size) ? std::string(buffer.get(), size)
                                               : std::string();
}

void check_wire() {
  std::unique_ptr<rt::World> world(new (std::nothrow) rt::World());
  const rt::Entity entity = world->create_scene_object();
  g_tests.check(world->add_mesh_scatter(entity, rt::MeshScatterComponent{}),
                "a scatter is added");
  const std::string plain = saved(*world);
  g_tests.check(!plain.empty() &&
                    (plain.find("\"layers\"") == std::string::npos) &&
                    (plain.find("\"mesh\"") == std::string::npos),
                "the default layer and nil references are not written");
  world->get_mesh_scatter_ptr(entity)->layers = 0x5U;
  const std::string masked = saved(*world);
  std::unique_ptr<rt::World> reread(new (std::nothrow) rt::World());
  rt::MeshScatterComponent back{};
  if (rt::load_scene(*reread, masked.data(), masked.size())) {
    reread->for_each<rt::MeshScatterComponent>(
        [&](rt::Entity, const rt::MeshScatterComponent &c) noexcept {
          back = c;
        });
  }
  g_tests.check(back.layers == 0x5U, "other layers are written and read back");
}

void check_references() {
  std::unique_ptr<rt::World> world(new (std::nothrow) rt::World());
  std::unique_ptr<engine::content::AssetCatalog> catalog(
      new (std::nothrow) engine::content::AssetCatalog());
  const rt::Entity entity = world->create_scene_object();
  rt::MeshScatterComponent scatter{};
  scatter.meshRef = engine::core::AssetRef{
      engine::core::AssetGuid{0x1234ULL, 0x5678ULL}, 0ULL};
  scatter.materialRef = engine::core::AssetRef{
      engine::core::AssetGuid{0x9abcULL, 0xdef0ULL}, 0ULL};
  engine::core::ValidationReport report{};
  if (world->add_mesh_scatter(entity, scatter)) {
    rt::validate_scene_asset_references(*world, *catalog, &report);
  }
  g_tests.check(report.count >= 2U,
                "an uncatalogued mesh and material are both reported");
}

} // namespace

int main() {
  check_refusals();
  check_instances();
  check_wire();
  check_references();
  return g_tests.finish("mesh_scatter");
}
