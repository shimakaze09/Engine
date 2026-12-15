// Pins what a Mesh Scatter emits through the production render prep
// pipeline (#1260): one draw per instance the camera sees, each placed by
// its entity's transform times mesh_scatter_instance_matrix, carrying the
// scatter's layers and shadow settings; the first kMeshScatterCpuInstances
// instances at most; instances outside the view culled one by one; and an
// off-screen scatter's instances kept for the directional shadow sweep
// that reaches them.

#include "../render_prep_harness.h"
#include "engine/core/job_system.h"
#include "engine/math/transform.h"
#include "engine/renderer/asset_database.h"
#include "engine/renderer/command_buffer.h"
#include "engine/renderer/mesh_loader.h"
#include "engine/runtime/mesh_scatter.h"
#include "engine/runtime/render_prep_pipeline.h"
#include "engine/runtime/world.h"

#include <algorithm>
#include <cmath>
#include <cstdint>
#include <cstdio>
#include <memory>
#include <new>

namespace {

using engine::math::Vec3;
using engine::runtime::Entity;
using engine::runtime::MeshScatterComponent;
namespace renderer = engine::renderer;
namespace rt = engine::runtime;

engine::content::AssetId
register_unit_mesh(renderer::AssetDatabase *database,
                   renderer::GpuMeshRegistry *registry) noexcept {
  renderer::GpuMesh mesh{};
  mesh.vertexCount = 3U;
  mesh.boundsHalfExtents = Vec3(0.05F, 0.05F, 0.05F);
  const renderer::MeshHandle handle =
      renderer::register_gpu_mesh(registry, mesh);
  const char *path = "integration://scatter-unit.mesh";
  const engine::content::AssetId id =
      engine::content::make_asset_id_from_path(path);
  if ((handle == renderer::kInvalidMeshHandle) ||
      !renderer::register_mesh_asset(database, id, path, handle)) {
    return engine::content::kInvalidAssetId;
  }
  return id;
}

/// Everything a render prep frame runs on.
struct Scene final {
  std::unique_ptr<rt::World> world{new (std::nothrow) rt::World()};
  std::unique_ptr<renderer::AssetDatabase> database{
      new (std::nothrow) renderer::AssetDatabase()};
  std::unique_ptr<renderer::GpuMeshRegistry> registry{
      new (std::nothrow) renderer::GpuMeshRegistry()};
  std::unique_ptr<renderer::CommandBufferBuilder> main{
      new (std::nothrow) renderer::CommandBufferBuilder()};
  std::unique_ptr<renderer::CommandBufferBuilder> auxiliary{
      new (std::nothrow) renderer::CommandBufferBuilder()};
  std::unique_ptr<rt::RenderPrepPipelineContext> context{
      new (std::nothrow) rt::RenderPrepPipelineContext()};

  bool ready() const noexcept {
    return (world != nullptr) && (database != nullptr) &&
           (registry != nullptr) && (main != nullptr) &&
           (auxiliary != nullptr) && (context != nullptr);
  }
};

Entity add_scatter(rt::World &world, const Vec3 &position,
                   const MeshScatterComponent &scatter) noexcept {
  rt::Transform transform{};
  transform.position = position;
  const Entity entity = world.create_scene_object(transform);
  return ((entity != rt::kInvalidEntity) &&
          world.add_mesh_scatter(entity, scatter))
             ? entity
             : rt::kInvalidEntity;
}

/// The camera at (0, 0, 10) looking at the origin; the sun sweeps every
/// box 100 units down.
bool prepare(Scene &scene) noexcept {
  renderer::CameraState camera{};
  camera.position = Vec3(0.0F, 0.0F, 10.0F);
  camera.target = Vec3(0.0F, 0.0F, 0.0F);
  rt::RenderPrepAuxiliaryInputs inputs{};
  inputs.directionalShadow = true;
  inputs.lightDirection = Vec3(0.0F, -1.0F, 0.0F);
  inputs.sweepDistance = 100.0F;
  return engine::tests::run_render_prep(scene.world.get(), scene.context.get(),
                                        scene.main.get(), scene.database.get(),
                                        scene.registry.get(),
                                        rt::make_render_prep_view(camera, 1.0F),
                                        256U, scene.auxiliary.get(), &inputs);
}

/// The draws of `entity` in `view`.
std::uint32_t count_of(const renderer::CommandBufferView &view,
                       Entity entity) noexcept {
  std::uint32_t count = 0U;
  for (std::uint32_t i = 0U; i < view.count; ++i) {
    count += (view.data[i].entity == entity.index) ? 1U : 0U;
  }
  return count;
}

/// True when every draw of `entity` in `view` sits where one of the
/// scatter's first `count` instances does, carries the scatter's layers
/// and Receive Shadows, and has exactly `passMask` once velocity is set
/// aside.
bool draws_match(const renderer::CommandBufferView &view, Entity entity,
                 const Vec3 &origin, const MeshScatterComponent &scatter,
                 std::uint32_t passMask) noexcept {
  for (std::uint32_t i = 0U; i < view.count; ++i) {
    const renderer::DrawCommand &draw = view.data[i];
    if (draw.entity != entity.index) {
      continue;
    }
    const Vec3 at(draw.modelMatrix.columns[3].x, draw.modelMatrix.columns[3].y,
                  draw.modelMatrix.columns[3].z);
    bool placed = false;
    for (std::uint32_t k = 0U;
         !placed && (k < std::min(scatter.count, rt::kMeshScatterCpuInstances));
         ++k) {
      const rt::MeshScatterInstance instance =
          rt::mesh_scatter_instance(scatter, k);
      placed = (std::fabs(at.x - (origin.x + instance.position.x)) <= 1e-5F) &&
               (std::fabs(at.y - (origin.y + instance.position.y)) <= 1e-5F) &&
               (std::fabs(at.z - (origin.z + instance.position.z)) <= 1e-5F);
    }
    const std::uint32_t bits =
        draw.passMask & ~static_cast<std::uint32_t>(renderer::kPassVelocity);
    if (!placed || (draw.layers != scatter.layers) ||
        (draw.receiveShadows != scatter.receiveShadows) || (bits != passMask)) {
      return false;
    }
  }
  return true;
}

int check(bool ok, const char *what) noexcept {
  if (!ok) {
    std::fprintf(stderr, "FAIL: %s\n", what);
    return 1;
  }
  return 0;
}

} // namespace

int main() {
  Scene scene{};
  if (!scene.ready()) {
    return 1;
  }
  renderer::clear_asset_database(scene.database.get());
  const engine::content::AssetId mesh =
      register_unit_mesh(scene.database.get(), scene.registry.get());
  // Past the cap, inside the view: exactly the cap is drawn.
  MeshScatterComponent capped{};
  capped.meshAssetId = mesh;
  capped.count = rt::kMeshScatterCpuInstances + 952U;
  capped.size = Vec3(4.0F, 0.0F, 4.0F);
  capped.seed = 3U;
  capped.layers = 0x3U;
  capped.castShadows = false;
  capped.receiveShadows = false;
  // Spread far wider than the view: some instances culled, some drawn.
  MeshScatterComponent wide = capped;
  wide.count = 200U;
  wide.size = Vec3(400.0F, 0.0F, 4.0F);
  wide.seed = 9U;
  wide.layers = engine::math::kRenderLayerDefault;
  wide.castShadows = true;
  wide.receiveShadows = true;
  // Above the view, under the sun's sweep: kept as shadow casters.
  MeshScatterComponent above = wide;
  above.count = 12U;
  above.size = Vec3(2.0F, 0.0F, 2.0F);
  const Vec3 cappedAt(0.0F, 0.0F, 0.0F);
  const Vec3 wideAt(0.0F, 0.0F, -5.0F);
  const Vec3 aboveAt(0.0F, 40.0F, 0.0F);
  const Entity cappedEntity = add_scatter(*scene.world, cappedAt, capped);
  const Entity wideEntity = add_scatter(*scene.world, wideAt, wide);
  const Entity aboveEntity = add_scatter(*scene.world, aboveAt, above);
  if ((mesh == engine::content::kInvalidAssetId) ||
      (cappedEntity == rt::kInvalidEntity) ||
      (wideEntity == rt::kInvalidEntity) ||
      (aboveEntity == rt::kInvalidEntity)) {
    return 2;
  }
  if (!engine::core::initialize_job_system(0U)) {
    return 3;
  }
  const bool ran = prepare(scene);
  engine::core::shutdown_job_system();
  if (!ran) {
    return 4;
  }
  const renderer::CommandBufferView main = scene.main->view();
  const renderer::CommandBufferView auxiliary = scene.auxiliary->view();
  const std::uint32_t wideDrawn = count_of(main, wideEntity);
  std::printf("capped %u, wide %u, above %u\n", count_of(main, cappedEntity),
              wideDrawn, count_of(auxiliary, aboveEntity));
  int failures = 0;
  failures +=
      check(count_of(main, cappedEntity) == rt::kMeshScatterCpuInstances,
            "a scatter past the cap draws exactly the cap");
  failures +=
      check(draws_match(main, cappedEntity, cappedAt, capped,
                        renderer::kPassCamera | renderer::kPassNoShadow),
            "each draw sits on an instance with the scatter's settings");
  failures += check((wideDrawn > 0U) && (wideDrawn < wide.count),
                    "instances outside the view are culled one by one");
  failures +=
      check(draws_match(main, wideEntity, wideAt, wide, renderer::kPassCamera),
            "a wide scatter's draws sit on its instances");
  failures += check((count_of(main, aboveEntity) == 0U) &&
                        (count_of(auxiliary, aboveEntity) == above.count) &&
                        draws_match(auxiliary, aboveEntity, aboveAt, above,
                                    renderer::kPassShadowCaster),
                    "an off-screen scatter casts into the sun's shadow");
  return (failures == 0) ? 0 : 10;
}
