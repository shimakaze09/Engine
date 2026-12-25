// Pins what a Mesh Scatter emits through the production render prep
// pipeline (#1260): one draw per instance the camera sees, each placed by
// its entity's transform times mesh_scatter_instance_matrix, carrying the
// scatter's layers and shadow settings; the first kMeshScatterCpuInstances
// instances at most; instances outside the view culled one by one; an
// off-screen scatter's instances kept for the directional shadow sweep
// that reaches them; and a mirrored entity's instances mirrored.
//
// With the frame's GPU instance sets (SceneInstanceSets) given to render
// prep, a scatter in a set keeps no camera draw but keeps its shadow
// casters, each marked kPassSetInstance so the directional cascades that
// draw the set skip it, and the set casts as the scatter does; the set holds
// every instance in world space, its content hash holds while nothing moves and
// changes when the scatter does; a set says whether its entity mirrors it; a
// scatter whose material is not physically based and opaque stays with render
// prep; and with sets disabled the list is empty.

#include "../render_prep_harness.h"
#include "engine/core/job_system.h"
#include "engine/math/transform.h"
#include "engine/renderer/asset_database.h"
#include "engine/renderer/command_buffer.h"
#include "engine/renderer/mesh_loader.h"
#include "engine/runtime/mesh_scatter.h"
#include "engine/runtime/render_prep_pipeline.h"
#include "engine/runtime/world.h"
#include "scene_instance_sets.h"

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
/// box 100 units down; `sets`, when given, draws its scatters for the
/// camera.
bool prepare(Scene &scene,
             const rt::SceneInstanceSets *sets = nullptr) noexcept {
  renderer::CameraState camera{};
  camera.position = Vec3(0.0F, 0.0F, 10.0F);
  camera.target = Vec3(0.0F, 0.0F, 0.0F);
  rt::RenderPrepAuxiliaryInputs inputs{};
  inputs.directionalShadow = true;
  inputs.lightDirection = Vec3(0.0F, -1.0F, 0.0F);
  inputs.sweepDistance = 100.0F;
  inputs.instanceSets = sets;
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

/// Whether the draws of `entity` in `view` all carry `bit` or all lack it.
bool every_draw(const renderer::CommandBufferView &view, Entity entity,
                std::uint32_t bit, bool set) noexcept {
  for (std::uint32_t i = 0U; i < view.count; ++i) {
    if ((view.data[i].entity == entity.index) &&
        (((view.data[i].passMask & bit) != 0U) != set)) {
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

/// The checks of render prep given the frame's instance sets. Collects
/// them as the pipeline does, before the prep, while every scatter is
/// placed as the first prep left it.
int check_sets(Scene &scene, rt::SceneInstanceSets &sets, Entity wideEntity,
               const MeshScatterComponent &wide) noexcept {
  int failures = 0;
  sets.collect(*scene.world, scene.database.get(), 1.0F, false);
  failures += check(sets.draw_list().count == 0U, "disabled sets list nothing");
  sets.collect(*scene.world, scene.database.get(), 1.0F, true);
  const renderer::InstanceSetList &list = sets.draw_list();
  const renderer::InstanceSetDraw *wideSet = nullptr;
  for (std::size_t i = 0U; i < list.count; ++i) {
    if (list.sets[i].key ==
        (static_cast<std::uint64_t>(wideEntity.generation) << 32U |
         wideEntity.index)) {
      wideSet = &list.sets[i];
    }
  }
  failures +=
      check((list.count == 3U) && (wideSet != nullptr) &&
                sets.draws(wideEntity) && (wideSet->count == wide.count),
            "every scatter with a loaded mesh is a set");
  if (wideSet == nullptr) {
    return failures + 1;
  }
  const rt::MeshScatterInstance last =
      rt::mesh_scatter_instance(wide, wide.count - 1U);
  const float *lastColumns =
      wideSet->instances + (static_cast<std::size_t>(wide.count - 1U) * 20U);
  failures += check(
      (std::fabs(lastColumns[12] - last.position.x) <= 1e-5F) &&
          (std::fabs(lastColumns[14] - (last.position.z - 5.0F)) <= 1e-5F) &&
          (lastColumns[15] == 1.0F) && (lastColumns[16] == 0.0F),
      "a set holds every instance in world space");
  const std::uint64_t still = wideSet->contentHash;
  sets.collect(*scene.world, scene.database.get(), 1.0F, true);
  // The list's storage is rewritten in place, in the same entity order.
  failures +=
      check(wideSet->contentHash == still, "a still scatter keeps its hash");
  failures += check(still != 0ULL, "a set carries a hash");
  if (!prepare(scene, &sets)) {
    return failures + 1;
  }
  const renderer::CommandBufferView main = scene.main->view();
  const renderer::CommandBufferView auxiliary = scene.auxiliary->view();
  failures +=
      check((count_of(main, wideEntity) == 0U) &&
                (count_of(auxiliary, wideEntity) > 0U) &&
                every_draw(auxiliary, wideEntity, renderer::kPassShadowCaster,
                           true) &&
                every_draw(auxiliary, wideEntity, renderer::kPassCamera, false),
            "a set's scatter keeps only its shadow casters");
  failures += check(
      every_draw(auxiliary, wideEntity, renderer::kPassSetInstance, true) &&
          (wideSet->castShadows == wide.castShadows),
      "a set's casters are marked as the set's, and the set casts");
  MeshScatterComponent *moved = scene.world->get_mesh_scatter_ptr(wideEntity);
  moved->seed = 10U;
  sets.collect(*scene.world, scene.database.get(), 1.0F, true);
  bool changed = false;
  for (std::size_t i = 0U; i < sets.draw_list().count; ++i) {
    changed = changed || (sets.draw_list().sets[i].contentHash != still &&
                          sets.draw_list().sets[i].count == wide.count);
  }
  failures += check(changed, "a changed scatter changes its hash");
  renderer::Material toon{};
  toon.shadingModel = renderer::ShadingModel::Toon;
  constexpr std::uint64_t kToon = 77ULL;
  moved->materialAssetId = kToon;
  const bool registered = renderer::register_material_asset(
      scene.database.get(), kToon, "integration://toon.mat", toon);
  sets.collect(*scene.world, scene.database.get(), 1.0F, true);
  failures += check(
      registered && !sets.draws(wideEntity) && (sets.draw_list().count == 2U),
      "a scatter of another shading model stays with render prep");
  if (!prepare(scene, &sets)) {
    return failures + 1;
  }
  failures += check(every_draw(scene.auxiliary->view(), wideEntity,
                               renderer::kPassSetInstance, false) &&
                        every_draw(scene.main->view(), wideEntity,
                                   renderer::kPassSetInstance, false),
                    "a scatter outside the sets casts as its own commands");
  return failures;
}

/// Whether `entity` has draws in `view` and each is a mirror image or none.
bool draws_are_mirrored(const renderer::CommandBufferView &view, Entity entity,
                        bool mirrored) noexcept {
  bool alike = count_of(view, entity) > 0U;
  for (std::uint32_t i = 0U; i < view.count; ++i) {
    if (view.data[i].entity == entity.index) {
      alike = alike && (view.data[i].mirrored == mirrored);
    }
  }
  return alike;
}

/// Two scatters alike, the second on an entity that mirrors: its instances,
/// drawn one by one or as a set, are the mirror images.
int check_mirrored_scatter(engine::content::AssetId mesh, Scene &scene,
                           rt::SceneInstanceSets &sets) noexcept {
  scene.world->reset_all_entities();
  MeshScatterComponent scatter{};
  scatter.meshAssetId = mesh;
  scatter.count = 8U;
  scatter.size = Vec3(2.0F, 0.0F, 2.0F);
  const Entity plain =
      add_scatter(*scene.world, Vec3(-2.0F, 0.0F, 0.0F), scatter);
  const Entity mirrored =
      add_scatter(*scene.world, Vec3(2.0F, 0.0F, 0.0F), scatter);
  rt::Transform transform{};
  if ((plain == rt::kInvalidEntity) || (mirrored == rt::kInvalidEntity) ||
      !scene.world->get_transform(mirrored, &transform)) {
    return check(false, "two scatters to compare");
  }
  transform.scale.x = -1.0F;
  if (!scene.world->add_transform(mirrored, transform) || !prepare(scene)) {
    return check(false, "a mirrored scatter to draw");
  }
  int failures =
      check(draws_are_mirrored(scene.main->view(), plain, false) &&
                draws_are_mirrored(scene.main->view(), mirrored, true),
            "a mirrored entity's instances draw mirrored, the others do not");
  sets.collect(*scene.world, scene.database.get(), 1.0F, true);
  const renderer::InstanceSetList &list = sets.draw_list();
  bool told = list.count == 2U;
  for (std::size_t i = 0U; i < list.count; ++i) {
    const bool second =
        static_cast<std::uint32_t>(list.sets[i].key) == mirrored.index;
    told = told && (list.sets[i].mirrored == second);
  }
  failures += check(told, "and so does its set");
  return failures;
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
  if (!prepare(scene)) {
    engine::core::shutdown_job_system();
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
  std::unique_ptr<rt::SceneInstanceSets> sets(new (std::nothrow)
                                                  rt::SceneInstanceSets());
  failures +=
      (sets != nullptr) ? check_sets(scene, *sets, wideEntity, wide) : 1;
  failures +=
      (sets != nullptr) ? check_mirrored_scatter(mesh, scene, *sets) : 1;
  engine::core::shutdown_job_system();
  return (failures == 0) ? 0 : 10;
}
