// Pins what render layers and Cast Shadows do to render prep (#937),
// through the production pipeline with a directional shadow sweep and a
// reflection probe as the auxiliary passes. Under a camera whose culling
// mask is layers 0 and 2: a mesh on layer 0, or on layers 1 and 2, is
// drawn; a mesh on layer 1 alone, or on no layer, is in neither list, so
// in no shadow map either; one on layer 1 that a probe reaches is kept for
// the probe alone; a mesh with Cast Shadows off is drawn marked
// kPassNoShadow; and one the camera does not see but the sweep reaches
// casts only when Cast Shadows is on. A mesh on one of the camera's
// overlay layers (#637), whatever its other layers, is drawn by the
// overlay pass alone: kPassOverlay in the auxiliary list while the camera
// sees it, in no shadow map, and nowhere once off-screen. A camera with
// the default mask draws every layer, and the culling and overlay masks a
// CameraManager evaluation carries are the ones the renderer's camera
// gets.

#include "../render_prep_harness.h"
#include "engine/core/job_system.h"
#include "engine/renderer/asset_database.h"
#include "engine/renderer/command_buffer.h"
#include "engine/renderer/mesh_loader.h"
#include "engine/runtime/camera_component_update.h"
#include "engine/runtime/camera_manager.h"
#include "engine/runtime/render_prep_pipeline.h"
#include "engine/runtime/world.h"

#include <cstdint>
#include <cstdio>
#include <iterator>
#include <memory>
#include <new>

namespace {

using engine::math::Vec3;
using engine::runtime::Entity;
namespace renderer = engine::renderer;

/// The culling mask the test camera draws: layers 0 and 2.
constexpr std::uint32_t kCameraMask = 0x5U;

/// The layer the test camera draws over its finished image: layer 3.
constexpr std::uint32_t kOverlayMask = 0x8U;

/// Pass bits a row expects in a list, or kAbsent for none.
constexpr std::uint32_t kAbsent = 0xFFFFFFFFU;

struct Row final {
  const char *what;
  Vec3 position;
  std::uint32_t layers;
  bool castShadows;
  std::uint32_t mainBits;
  std::uint32_t auxiliaryBits;
  Entity entity = engine::runtime::kInvalidEntity;
};

engine::content::AssetId
register_unit_mesh(renderer::AssetDatabase *database,
                   renderer::GpuMeshRegistry *registry) noexcept {
  renderer::GpuMesh mesh{};
  mesh.vertexCount = 3U;
  mesh.boundsHalfExtents = Vec3(0.5F, 0.5F, 0.5F);
  const renderer::MeshHandle handle =
      renderer::register_gpu_mesh(registry, mesh);
  const char *path = "integration://layers-unit.mesh";
  const engine::content::AssetId id =
      engine::content::make_asset_id_from_path(path);
  if ((handle == renderer::kInvalidMeshHandle) ||
      !renderer::register_mesh_asset(database, id, path, handle)) {
    return engine::content::kInvalidAssetId;
  }
  return id;
}

Entity add_mesh(engine::runtime::World &world, engine::content::AssetId mesh,
                const Row &row) noexcept {
  engine::runtime::Transform transform{};
  transform.position = row.position;
  const Entity entity = world.create_scene_object(transform);
  engine::runtime::MeshComponent component{};
  component.meshAssetId = mesh;
  component.layers = row.layers;
  component.castShadows = row.castShadows;
  if ((entity == engine::runtime::kInvalidEntity) ||
      !world.add_mesh_component(entity, component)) {
    return engine::runtime::kInvalidEntity;
  }
  return entity;
}

/// The pass bits of `entity`'s draw in `view`, or kAbsent.
std::uint32_t bits_of(const renderer::CommandBufferView &view,
                      Entity entity) noexcept {
  for (std::uint32_t i = 0U; i < view.count; ++i) {
    if (view.data[i].entity == entity.index) {
      // Velocity depends on the frame history, not on layers.
      return view.data[i].passMask &
             ~static_cast<std::uint32_t>(renderer::kPassVelocity);
    }
  }
  return kAbsent;
}

/// The auxiliary passes: the sun sweeps every box 100 units down (-y), and
/// a probe at (0, 0, -40) captures out to 2 units.
engine::runtime::RenderPrepAuxiliaryInputs auxiliary_inputs() noexcept {
  engine::runtime::RenderPrepAuxiliaryInputs inputs{};
  inputs.directionalShadow = true;
  inputs.lightDirection = Vec3(0.0F, -1.0F, 0.0F);
  inputs.sweepDistance = 100.0F;
  inputs.probeCount = 1U;
  inputs.probeSpheres[0].position = Vec3(0.0F, 0.0F, -40.0F);
  inputs.probeSpheres[0].radius = 2.0F;
  return inputs;
}

/// Everything a render prep frame runs on.
struct Scene final {
  std::unique_ptr<engine::runtime::World> world{new (std::nothrow)
                                                    engine::runtime::World()};
  std::unique_ptr<renderer::AssetDatabase> database{
      new (std::nothrow) renderer::AssetDatabase()};
  std::unique_ptr<renderer::GpuMeshRegistry> registry{
      new (std::nothrow) renderer::GpuMeshRegistry()};
  std::unique_ptr<renderer::CommandBufferBuilder> main{
      new (std::nothrow) renderer::CommandBufferBuilder()};
  std::unique_ptr<renderer::CommandBufferBuilder> auxiliary{
      new (std::nothrow) renderer::CommandBufferBuilder()};
  std::unique_ptr<engine::runtime::RenderPrepPipelineContext> context{
      new (std::nothrow) engine::runtime::RenderPrepPipelineContext()};

  bool ready() const noexcept {
    return (world != nullptr) && (database != nullptr) &&
           (registry != nullptr) && (main != nullptr) &&
           (auxiliary != nullptr) && (context != nullptr);
  }
};

bool prepare(Scene &scene, std::uint32_t cullingMask) noexcept {
  renderer::CameraState camera{};
  camera.position = Vec3(0.0F, 0.0F, 10.0F);
  camera.target = Vec3(0.0F, 0.0F, 0.0F);
  camera.cullingMask = cullingMask;
  camera.overlayMask = kOverlayMask;
  const engine::runtime::RenderPrepView view =
      engine::runtime::make_render_prep_view(camera, 1.0F);
  if ((view.cullingMask != cullingMask) || (view.overlayMask != kOverlayMask)) {
    return false;
  }
  const engine::runtime::RenderPrepAuxiliaryInputs inputs = auxiliary_inputs();
  return engine::tests::run_render_prep(scene.world.get(), scene.context.get(),
                                        scene.main.get(), scene.database.get(),
                                        scene.registry.get(), view, 256U,
                                        scene.auxiliary.get(), &inputs);
}

int check_rows(const Scene &scene, const Row *rows,
               std::size_t count) noexcept {
  int failures = 0;
  for (std::size_t i = 0U; i < count; ++i) {
    const std::uint32_t main = bits_of(scene.main->view(), rows[i].entity);
    const std::uint32_t aux = bits_of(scene.auxiliary->view(), rows[i].entity);
    if ((main != rows[i].mainBits) || (aux != rows[i].auxiliaryBits)) {
      std::fprintf(stderr,
                   "FAIL: %s: main %08x (want %08x), auxiliary %08x (want "
                   "%08x)\n",
                   rows[i].what, main, rows[i].mainBits, aux,
                   rows[i].auxiliaryBits);
      ++failures;
    }
  }
  return failures;
}

/// A CameraManager evaluation hands the winning camera's culling and
/// overlay masks to the renderer's camera.
int check_camera_mask_reaches_the_renderer() noexcept {
  engine::runtime::CameraManager manager{};
  engine::runtime::CameraEntry entry{};
  entry.cullingMask = kCameraMask;
  entry.overlayMask = kOverlayMask;
  if (!manager.push_camera(Entity{1U, 1U}, entry, 1.0F)) {
    return 30;
  }
  engine::runtime::CameraEntry evaluated{};
  manager.evaluate(0.0F, &evaluated);
  const renderer::CameraState state =
      engine::runtime::camera_state_of(evaluated);
  return ((state.cullingMask == kCameraMask) &&
          (state.overlayMask == kOverlayMask))
             ? 0
             : 31;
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
  if (mesh == engine::content::kInvalidAssetId) {
    return 2;
  }
  constexpr std::uint32_t kCamera = renderer::kPassCamera;
  constexpr std::uint32_t kNoShadow =
      renderer::kPassCamera | renderer::kPassNoShadow;
  constexpr std::uint32_t kCaster = renderer::kPassShadowCaster;
  constexpr std::uint32_t kProbe = renderer::kPassReflectionProbe;
  constexpr std::uint32_t kOverlay = renderer::kPassOverlay;
  // Above the camera's view at y = 30, the sweep reaches down into it.
  Row rows[] = {
      {"a mesh on layer 0", Vec3(0.0F, 0.0F, 0.0F), 0x1U, true, kCamera,
       kAbsent},
      {"a mesh on layers 1 and 2", Vec3(1.0F, 0.0F, 0.0F), 0x6U, true, kCamera,
       kAbsent},
      {"a mesh on layer 1 alone", Vec3(-1.0F, 0.0F, 0.0F), 0x2U, true, kAbsent,
       kAbsent},
      {"a mesh on no layer", Vec3(2.0F, 0.0F, 0.0F), 0x0U, true, kAbsent,
       kAbsent},
      {"a hidden mesh the probe reaches", Vec3(0.0F, 0.0F, -40.0F), 0x2U, true,
       kAbsent, kProbe},
      {"a visible mesh that casts no shadow", Vec3(-2.0F, 0.0F, 0.0F), 0x1U,
       false, kNoShadow, kAbsent},
      {"an off-screen mesh the sweep reaches", Vec3(0.0F, 30.0F, 0.0F), 0x1U,
       true, kAbsent, kCaster},
      {"an off-screen mesh that casts no shadow", Vec3(1.0F, 30.0F, 0.0F), 0x1U,
       false, kAbsent, kAbsent},
      {"an off-screen mesh on a hidden layer", Vec3(-1.0F, 30.0F, 0.0F), 0x2U,
       true, kAbsent, kAbsent},
      {"a mesh on the overlay layer", Vec3(0.0F, 1.0F, 0.0F), 0x8U, true,
       kAbsent, kOverlay},
      {"a mesh on a drawn and the overlay layer", Vec3(1.0F, 1.0F, 0.0F), 0x9U,
       true, kAbsent, kOverlay},
      {"an off-screen mesh on the overlay layer", Vec3(2.0F, 30.0F, 0.0F), 0x8U,
       true, kAbsent, kAbsent},
  };
  for (Row &row : rows) {
    row.entity = add_mesh(*scene.world, mesh, row);
    if (row.entity == engine::runtime::kInvalidEntity) {
      std::fprintf(stderr, "could not author: %s\n", row.what);
      return 3;
    }
  }
  if (!engine::core::initialize_job_system(0U)) {
    return 4;
  }
  const bool masked = prepare(scene, kCameraMask);
  const int maskedFailures =
      masked ? check_rows(scene, rows, std::size(rows)) : 0;
  // Every layer drawn: the layer-1 mesh is the camera's again.
  const bool everything = prepare(scene, engine::math::kRenderLayersAll);
  const std::uint32_t hiddenBits = bits_of(scene.main->view(), rows[2].entity);
  engine::core::shutdown_job_system();
  if (!masked || !everything) {
    return 5;
  }
  if (maskedFailures != 0) {
    return 10;
  }
  if (hiddenBits != kCamera) {
    std::fprintf(stderr, "FAIL: the default mask hides layer 1 (%08x)\n",
                 hiddenBits);
    return 11;
  }
  return check_camera_mask_reaches_the_renderer();
}
