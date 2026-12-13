// Pins what render prep tells the velocity pass, through the production
// pipeline. A mesh drawn last frame with another model matrix carries
// kPassVelocity and that matrix. A mesh drawn where it was, and one this
// view did not draw last frame, carry neither. A new entity on a reused
// index does not inherit the old one's history, and neither do new world
// contents. Each view keeps its own history.

#include "../render_prep_harness.h"
#include "engine/core/job_system.h"
#include "engine/math/mat4.h"
#include "engine/renderer/asset_database.h"
#include "engine/renderer/command_buffer.h"
#include "engine/renderer/mesh_loader.h"
#include "engine/runtime/render_prep_pipeline.h"
#include "engine/runtime/world.h"

#include <cstdint>
#include <cstdio>
#include <memory>
#include <new>

namespace {

namespace rd = engine::renderer;
namespace rt = engine::runtime;
using engine::math::Vec3;

int g_failures = 0;

void check(bool condition, const char *what) noexcept {
  if (!condition) {
    std::fprintf(stderr, "FAIL: %s\n", what);
    ++g_failures;
  }
}

engine::content::AssetId register_unit_mesh(rd::AssetDatabase *database,
                                            rd::GpuMeshRegistry *registry) {
  rd::GpuMesh mesh{};
  mesh.vertexCount = 3U;
  mesh.boundsHalfExtents = Vec3(0.5F, 0.5F, 0.5F);
  const rd::MeshHandle handle = rd::register_gpu_mesh(registry, mesh);
  const char *path = "integration://motion-unit.mesh";
  const engine::content::AssetId id =
      engine::content::make_asset_id_from_path(path);
  if ((handle == rd::kInvalidMeshHandle) ||
      !rd::register_mesh_asset(database, id, path, handle)) {
    return engine::content::kInvalidAssetId;
  }
  return id;
}

rt::Entity add_mesh(rt::World &world, engine::content::AssetId mesh,
                    const Vec3 &position) {
  rt::Transform transform{};
  transform.position = position;
  const rt::Entity entity = world.create_scene_object(transform);
  rt::MeshComponent component{};
  component.meshAssetId = mesh;
  if ((entity == rt::kInvalidEntity) ||
      !world.add_mesh_component(entity, component)) {
    return rt::kInvalidEntity;
  }
  return entity;
}

bool move(rt::World &world, rt::Entity entity, const Vec3 &position) {
  rt::Transform transform{};
  transform.position = position;
  return world.add_transform(entity, transform);
}

/// One view: its render prep context and the draws its last frame made.
struct View final {
  std::unique_ptr<rt::RenderPrepPipelineContext> context{
      new (std::nothrow) rt::RenderPrepPipelineContext()};
  std::unique_ptr<rd::CommandBufferBuilder> draws{
      new (std::nothrow) rd::CommandBufferBuilder()};
};

/// The draw of `entity` in `view`'s last frame, or null.
const rd::DrawCommand *draw_of(const View &view, rt::Entity entity) {
  const rd::DrawCommand *draws = view.draws->view().data;
  const std::uint32_t count = view.draws->view().count;
  for (std::uint32_t i = 0U; i < count; ++i) {
    if (draws[i].entity == entity.index) {
      return draws + i;
    }
  }
  return nullptr;
}

bool moving(const View &view, rt::Entity entity) {
  const rd::DrawCommand *draw = draw_of(view, entity);
  return (draw != nullptr) && ((draw->passMask & rd::kPassVelocity) != 0U);
}

/// Whether `entity` was drawn moving from `from` to `to` along x.
bool moved_along_x(const View &view, rt::Entity entity, float from, float to) {
  const rd::DrawCommand *draw = draw_of(view, entity);
  return moving(view, entity) &&
         (draw->previousModelMatrix.columns[3].x == from) &&
         (draw->modelMatrix.columns[3].x == to);
}

struct Scene final {
  rt::World *world = nullptr;
  rd::AssetDatabase *database = nullptr;
  rd::GpuMeshRegistry *registry = nullptr;
  rt::RenderPrepView prepView{};
};

bool frame(const Scene &scene, View &view) {
  return engine::tests::run_render_prep(scene.world, view.context.get(),
                                        view.draws.get(), scene.database,
                                        scene.registry, scene.prepView);
}

void check_motion(const Scene &scene, engine::content::AssetId mesh) {
  rt::World &world = *scene.world;
  View game;
  View other;
  const rt::Entity still = add_mesh(world, mesh, Vec3(0.0F, 0.0F, 0.0F));
  const rt::Entity mover = add_mesh(world, mesh, Vec3(-2.0F, 0.0F, 0.0F));
  const rt::Entity hidden = add_mesh(world, mesh, Vec3(100.0F, 0.0F, 0.0F));
  check((still != rt::kInvalidEntity) && (mover != rt::kInvalidEntity) &&
            (hidden != rt::kInvalidEntity) && frame(scene, game),
        "the first frame prepares");
  check(!moving(game, still) && !moving(game, mover) &&
            (draw_of(game, hidden) == nullptr),
        "nothing moves on a view's first frame");

  check(move(world, mover, Vec3(-1.0F, 0.0F, 0.0F)) &&
            move(world, hidden, Vec3(2.0F, 0.0F, 0.0F)) &&
            frame(scene, game) && frame(scene, other),
        "the second frame prepares");
  check(moved_along_x(game, mover, -2.0F, -1.0F),
        "a moved mesh carries where it was drawn the frame before");
  check(!moving(game, still), "a mesh drawn where it was does not move");
  check((draw_of(game, hidden) != nullptr) && !moving(game, hidden),
        "a mesh the view did not draw last frame does not move");
  check(!moving(other, mover), "another view keeps its own history");

  check(frame(scene, game), "the third frame prepares");
  check(!moving(game, mover), "a mesh that stopped does not move");

  check(world.destroy_entity(mover), "the mover is destroyed");
  const rt::Entity reused = add_mesh(world, mesh, Vec3(3.0F, 0.0F, 0.0F));
  check((reused.index == mover.index) && frame(scene, game) &&
            !moving(game, reused),
        "a new entity on a reused index does not inherit its history");

  world.mark_content_replaced(world.content_epoch());
  check(move(world, still, Vec3(1.0F, 0.0F, 0.0F)) && frame(scene, game) &&
            !moving(game, still),
        "new world contents leave every history stale");
}

} // namespace

int main() {
  std::unique_ptr<rt::World> world(new (std::nothrow) rt::World());
  std::unique_ptr<rd::AssetDatabase> database(new (std::nothrow)
                                                  rd::AssetDatabase());
  std::unique_ptr<rd::GpuMeshRegistry> registry(new (std::nothrow)
                                                    rd::GpuMeshRegistry());
  if ((world == nullptr) || (database == nullptr) || (registry == nullptr)) {
    return 1;
  }
  rd::clear_asset_database(database.get());
  const engine::content::AssetId mesh =
      register_unit_mesh(database.get(), registry.get());
  if ((mesh == engine::content::kInvalidAssetId) ||
      !engine::core::initialize_job_system(0U)) {
    return 2;
  }
  rd::CameraState camera{};
  camera.position = Vec3(0.0F, 0.0F, 10.0F);
  camera.target = Vec3(0.0F, 0.0F, 0.0F);
  const Scene scene{world.get(), database.get(), registry.get(),
                    rt::make_render_prep_view(camera, 1.0F)};
  check_motion(scene, mesh);
  engine::core::shutdown_job_system();
  std::printf("render_prep_motion: %d failure(s)\n", g_failures);
  return (g_failures == 0) ? 0 : 10;
}
