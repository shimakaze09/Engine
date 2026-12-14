// Verifies that the reference pass loads the materials a World names
// wherever under the mount they live, not only from the materials folder
// the bootstrap loads (#806), through request_referenced_mesh_assets:
// - a Mesh component's material outside materials/ loads with its own
//   fields, as does a Material Slots component's;
// - a later pass loads nothing again;
// - a material whose file does not parse is reported once and not tried
//   again, and an id the catalog holds as something else is reported and
//   not loaded.

#include <cstdio>
#include <filesystem>
#include <fstream>
#include <memory>
#include <new>
#include <string>

#include "engine/content/asset_catalog.h"
#include "engine/content/asset_identity.h"
#include "engine/core/vfs.h"
#include "engine/renderer/asset_database.h"
#include "engine/runtime/service_registry.h"
#include "engine/runtime/world.h"
#include "mesh_reference_resolution.h"

#include "../material_ref_fixture.h"
#include "../test_harness.h"

namespace {

namespace content = engine::content;
namespace runtime = engine::runtime;

engine::tests::TestContext g_tests{};

constexpr const char *kRoot = "material_reference_load_root";
constexpr const char *kRed = "mrl/props/red.mat";
constexpr const char *kBlue = "mrl/models/hero/blue.mat";
constexpr const char *kBroken = "mrl/props/broken.mat";
constexpr const char *kTexture = "mrl/props/not_a_material.png";

bool write_text(const std::filesystem::path &path, const char *text) {
  std::error_code ec{};
  std::filesystem::create_directories(path.parent_path(), ec);
  std::ofstream out(path, std::ios::binary | std::ios::trunc);
  out << text;
  return out.good();
}

/// The materials and the texture, on disk under kRoot (mounted as "mrl")
/// and catalogued as the mount walk would catalogue them.
bool write_and_catalogue(content::AssetCatalog *catalog,
                         engine::core::AssetRef refs[4]) {
  const std::filesystem::path root(kRoot);
  if (!write_text(root / "props/red.mat",
                  "{\"version\":4,\"albedo\":[1,0,0],\"roughness\":0.25}") ||
      !write_text(root / "models/hero/blue.mat",
                  "{\"version\":4,\"albedo\":[0,0,1],\"metallic\":0.75}") ||
      !write_text(root / "props/broken.mat", "{\"version\":4,") ||
      !write_text(root / "props/not_a_material.png", "png")) {
    return false;
  }
  const char *const paths[4] = {kRed, kBlue, kBroken};
  for (std::size_t i = 0U; i < 3U; ++i) {
    const engine::tests::MaterialRefText text =
        engine::tests::catalog_material(catalog, paths[i]);
    if ((text.text[0] == '\0') ||
        !content::parse_asset_ref(text.text, &refs[i])) {
      return false;
    }
  }
  const engine::tests::MaterialRefText texture =
      engine::tests::catalog_texture(catalog, kTexture);
  return (texture.text[0] != '\0') &&
         content::parse_asset_ref(texture.text, &refs[3]);
}

/// An entity whose Mesh component names `material` and whose Material
/// Slots name `slot1` in slot 1.
bool add_entity(runtime::World &world, const engine::core::AssetRef &material,
                const engine::core::AssetRef &slot1) {
  const runtime::Entity entity =
      world.create_scene_object(runtime::Transform{});
  runtime::MeshComponent mesh{};
  mesh.materialRef = material;
  runtime::MaterialSlotsComponent slots{};
  slots.materialRefs[0] = slot1;
  return (entity != runtime::kInvalidEntity) &&
         world.add_mesh_component(entity, mesh) &&
         world.add_material_slots(entity, slots);
}

void check_loads(runtime::World &world,
                 runtime::EngineAssetDatabaseService &service) {
  engine::UnresolvedMeshReports reports{};
  const engine::MeshResolutionPass first =
      engine::request_referenced_mesh_assets(world, &service, &reports);
  const engine::renderer::Material *red =
      engine::renderer::find_material_params(
          service.database, content::make_asset_id_from_path(kRed));
  const engine::renderer::Material *blue =
      engine::renderer::find_material_params(
          service.database, content::make_asset_id_from_path(kBlue));
  g_tests.check((red != nullptr) && (red->albedo.x == 1.0F) &&
                    (red->albedo.z == 0.0F) && (red->roughness == 0.25F),
                "a Mesh component's material outside materials/ loads with "
                "its own fields");
  g_tests.check((blue != nullptr) && (blue->albedo.z == 1.0F) &&
                    (blue->metallic == 0.75F),
                "a Material Slots component's material loads too");
  g_tests.check(first.materialsLoaded == 2U, "two materials load");
  g_tests.check(first.unresolved == 2U,
                "the broken material and the texture are each reported");
  g_tests.check(
      engine::renderer::material_asset_state(
          service.database, content::make_asset_id_from_path(kBroken)) ==
          content::AssetState::Unloaded,
      "a material that does not parse is not loaded");

  const engine::MeshResolutionPass again =
      engine::request_referenced_mesh_assets(world, &service, &reports);
  g_tests.check((again.materialsLoaded == 0U) && (again.unresolved == 0U),
                "a later pass loads nothing again and retries no failure");
}

} // namespace

int main() {
  std::error_code ec{};
  std::filesystem::remove_all(kRoot, ec);
  std::unique_ptr<content::AssetCatalog> catalog(new (std::nothrow)
                                                     content::AssetCatalog());
  std::unique_ptr<engine::renderer::AssetDatabase> database(
      new (std::nothrow) engine::renderer::AssetDatabase());
  std::unique_ptr<runtime::World> world(new (std::nothrow) runtime::World());
  if ((catalog == nullptr) || (database == nullptr) || (world == nullptr) ||
      !engine::core::initialize_vfs() || !engine::core::mount("mrl", kRoot)) {
    std::fprintf(stderr, "FAIL: setup\n");
    return 1;
  }
  engine::core::AssetRef refs[4] = {};
  g_tests.check(write_and_catalogue(catalog.get(), refs),
                "the materials are written and catalogued");
  g_tests.check(add_entity(*world, refs[0], refs[1]) &&
                    add_entity(*world, refs[2], refs[3]),
                "two entities name the materials");
  runtime::EngineAssetDatabaseService service{};
  service.database = database.get();
  service.catalog = catalog.get();
  check_loads(*world, service);
  engine::core::shutdown_vfs();
  std::filesystem::remove_all(kRoot, ec);
  return g_tests.finish("material_reference_load");
}
