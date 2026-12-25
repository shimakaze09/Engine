// Verifies the model matrix render prep draws an entity with between two fixed
// steps, through the production pipeline (#1687). A child turned under a
// stretched or a mirrored parent has a matrix that no one rotation and scale
// make up, and blending those drew it in another shape while the game played.
// Standing still, it has to be drawn with the very matrix the World composed;
// carried along by its parent, in the same shape on its way; and turning, from
// the last step's matrix to this one's with its volume kept.

#include "../render_prep_harness.h"
#include "../test_harness.h"

#include "engine/core/job_system.h"
#include "engine/math/mat4.h"
#include "engine/math/quat.h"
#include "engine/math/vec3.h"
#include "engine/renderer/asset_database.h"
#include "engine/renderer/command_buffer.h"
#include "engine/renderer/mesh_loader.h"
#include "engine/runtime/render_prep_pipeline.h"
#include "engine/runtime/world.h"

#include <algorithm>
#include <cmath>
#include <cstddef>
#include <cstdint>
#include <cstdio>
#include <memory>
#include <new>

namespace {

namespace rd = engine::renderer;
namespace rt = engine::runtime;
using engine::math::Mat4;
using engine::math::Vec3;
using engine::math::Vec4;

engine::tests::TestContext g_tests;

engine::content::AssetId register_unit_mesh(rd::AssetDatabase *database,
                                            rd::GpuMeshRegistry *registry) {
  rd::GpuMesh mesh{};
  mesh.vertexCount = 3U;
  mesh.boundsHalfExtents = Vec3(0.5F, 0.5F, 0.5F);
  const rd::MeshHandle handle = rd::register_gpu_mesh(registry, mesh);
  const char *path = "integration://between-steps-unit.mesh";
  const engine::content::AssetId id =
      engine::content::make_asset_id_from_path(path);
  if ((handle == rd::kInvalidMeshHandle) ||
      !rd::register_mesh_asset(database, id, path, handle)) {
    return engine::content::kInvalidAssetId;
  }
  return id;
}

/// A World with one mesh under one parent, and what draws it.
struct Stage final {
  std::unique_ptr<rt::World> world{new (std::nothrow) rt::World()};
  std::unique_ptr<rd::AssetDatabase> database{new (std::nothrow)
                                                  rd::AssetDatabase()};
  std::unique_ptr<rd::GpuMeshRegistry> registry{new (std::nothrow)
                                                    rd::GpuMeshRegistry()};
  std::unique_ptr<rt::RenderPrepPipelineContext> context{
      new (std::nothrow) rt::RenderPrepPipelineContext()};
  std::unique_ptr<rd::CommandBufferBuilder> draws{
      new (std::nothrow) rd::CommandBufferBuilder()};
  rt::RenderPrepView view{};
  rt::Transform parentPose{};
  rt::Transform childPose{};
  rt::Entity parent = rt::kInvalidEntity;
  rt::Entity child = rt::kInvalidEntity;

  bool allocated() const noexcept {
    return (world != nullptr) && (database != nullptr) &&
           (registry != nullptr) && (context != nullptr) && (draws != nullptr);
  }
};

/// Hangs a mesh turned about `axis` under a parent of `scale`.
bool build(Stage &stage, const Vec3 &scale, const Vec3 &axis) noexcept {
  rd::clear_asset_database(stage.database.get());
  rt::MeshComponent mesh{};
  mesh.meshAssetId =
      register_unit_mesh(stage.database.get(), stage.registry.get());
  rd::CameraState camera{};
  camera.position = Vec3(0.0F, 0.0F, 10.0F);
  camera.target = Vec3(0.0F, 0.0F, 0.0F);
  stage.view = rt::make_render_prep_view(camera, 1.0F);
  stage.world->end_frame_phase();
  stage.parentPose.position = Vec3(0.5F, 0.25F, 0.0F);
  stage.parentPose.scale = scale;
  stage.parent = stage.world->create_scene_object(stage.parentPose);
  stage.childPose.position = Vec3(0.25F, 0.0F, 0.0F);
  stage.childPose.rotation = engine::math::from_axis_angle(axis, 0.7F);
  stage.childPose.scale = Vec3(1.0F, 0.5F, 0.25F);
  stage.childPose.parentId = stage.world->persistent_id(stage.parent);
  stage.child = stage.world->create_scene_object(stage.childPose);
  return (mesh.meshAssetId != engine::content::kInvalidAssetId) &&
         (stage.parent != rt::kInvalidEntity) &&
         (stage.child != rt::kInvalidEntity) &&
         stage.world->add_mesh_component(stage.child, mesh);
}

/// Begins a fixed step, which makes the poses so far the previous step's.
void begin_step(Stage &stage) noexcept {
  stage.world->begin_update_phase();
  stage.world->end_frame_phase();
}

/// The matrix the child is drawn with at `alpha` of the way through the step;
/// all zero when it is not drawn.
Mat4 drawn_at(Stage &stage, float alpha) noexcept {
  const Vec4 zero(0.0F, 0.0F, 0.0F, 0.0F);
  const Mat4 none(zero, zero, zero, zero);
  if (!engine::tests::run_render_prep(stage.world.get(), stage.context.get(),
                                      stage.draws.get(), stage.database.get(),
                                      stage.registry.get(), stage.view, 256U,
                                      nullptr, nullptr, alpha)) {
    return none;
  }
  const rd::CommandBufferView draws = stage.draws->view();
  return (draws.count == 1U) ? draws.data[0].modelMatrix : none;
}

Mat4 composed(const Stage &stage) noexcept {
  const rt::WorldTransform *world =
      stage.world->get_world_transform_read_ptr(stage.child);
  return (world != nullptr) ? world->matrix : Mat4();
}

/// The largest difference between two matrices' elements in columns `first` to
/// 3, the translation being column 3.
float apart(const Mat4 &a, const Mat4 &b, std::size_t first,
            std::size_t last) noexcept {
  float most = 0.0F;
  for (std::size_t column = first; column <= last; ++column) {
    const Vec4 d = engine::math::sub(a.columns[column], b.columns[column]);
    most = std::max(
        {most, std::fabs(d.x), std::fabs(d.y), std::fabs(d.z), std::fabs(d.w)});
  }
  return most;
}

/// The volume the unit box has under a matrix, negative when mirrored.
float volume(const Mat4 &m) noexcept {
  const Vec3 x(m.columns[0].x, m.columns[0].y, m.columns[0].z);
  const Vec3 y(m.columns[1].x, m.columns[1].y, m.columns[1].z);
  const Vec3 z(m.columns[2].x, m.columns[2].y, m.columns[2].z);
  return engine::math::dot(engine::math::cross(x, y), z);
}

/// EXPECTATION: standing still, the child is drawn with the World's own
/// matrix, to the bit, however far the frame is into the step.
void check_still(Stage &stage) noexcept {
  begin_step(stage);
  bool same = true;
  for (const float alpha : {0.0F, 0.25F, 0.5F, 0.9F, 1.0F}) {
    const Mat4 drawn = drawn_at(stage, alpha);
    same = same && (apart(drawn, composed(stage), 0U, 3U) == 0.0F);
  }
  g_tests.check(same, "a still child is drawn with its composed matrix");
}

/// EXPECTATION: a parent that slides carries the child along in its shape,
/// drawn as far along the way as the frame is into the step.
void check_carried(Stage &stage) noexcept {
  begin_step(stage);
  const Mat4 before = composed(stage);
  stage.parentPose.position.x += 1.0F;
  const bool moved = stage.world->add_transform(stage.parent, stage.parentPose);
  const Mat4 drawn = drawn_at(stage, 0.25F);
  g_tests.check(moved && (apart(drawn, composed(stage), 0U, 2U) == 0.0F),
                "a carried child keeps its shape");
  // Every position here is a sum of a few quarters, which floats hold.
  g_tests.check((drawn.columns[3].x == (before.columns[3].x + 0.25F)) &&
                    (drawn.columns[3].y == before.columns[3].y),
                "a carried child is a quarter of the way along");
}

/// EXPECTATION: a child that turns is drawn from the last step's matrix to
/// this one's, and halfway between them with its volume. Under a stretched
/// parent its axes lean another way as it turns, and go there in a straight
/// line, which brings the two that turn closer by the cosine of half the turn.
void check_turning(Stage &stage, const Vec3 &axis) noexcept {
  constexpr float kTurn = 0.5F;
  begin_step(stage);
  const Mat4 before = composed(stage);
  stage.childPose.rotation = engine::math::from_axis_angle(axis, 0.7F + kTurn);
  const bool turned = stage.world->add_transform(stage.child, stage.childPose);
  const Mat4 start = drawn_at(stage, 0.0F);
  const Mat4 middle = drawn_at(stage, 0.5F);
  const Mat4 end = drawn_at(stage, 1.0F);
  // The way back out of the turned frame rounds each element of up to 3 a few
  // times: eight units in the last place of 3.
  constexpr float kRounding = 8.0F * 2.4e-7F;
  g_tests.check(turned && (apart(start, before, 0U, 3U) <= kRounding),
                "a turning child starts from the last step's matrix");
  g_tests.check(apart(end, composed(stage), 0U, 3U) == 0.0F,
                "a turning child ends at this step's matrix");
  g_tests.check(apart(middle, before, 0U, 2U) > 0.05F,
                "a turning child has turned halfway through the step");
  const bool stretched = std::fabs(stage.parentPose.scale.x) != 1.0F;
  const float closer = stretched ? std::cos(0.5F * kTurn) : 1.0F;
  const float kept = volume(middle) / volume(before);
  g_tests.check((kept >= ((closer * closer) - kRounding)) &&
                    (kept <= (1.0F + kRounding)),
                "a turning child keeps its volume");
}

int run(const char *name, const Vec3 &scale, const Vec3 &axis) noexcept {
  Stage stage;
  if (!stage.allocated() || !build(stage, scale, axis)) {
    std::fprintf(stderr, "FAIL: %s: no scene\n", name);
    return 1;
  }
  const int before = g_tests.failed();
  static_cast<void>(drawn_at(stage, 1.0F));
  check_still(stage);
  check_carried(stage);
  check_turning(stage, axis);
  std::printf("%s: %d failed\n", name, g_tests.failed() - before);
  return 0;
}

} // namespace

int main() {
  if (!engine::core::initialize_job_system(0U)) {
    return 2;
  }
  const Vec3 upright(0.0F, 1.0F, 0.0F);
  const Vec3 forward(0.0F, 0.0F, 1.0F);
  const int result =
      run("a plain parent", Vec3(1.0F, 1.0F, 1.0F), forward) +
      run("a stretched parent", Vec3(3.0F, 1.0F, 1.0F), upright) +
      run("a mirrored parent", Vec3(-1.0F, 1.0F, 1.0F), forward) +
      run("a stretched, mirrored parent", Vec3(2.0F, -1.0F, 1.0F), forward);
  engine::core::shutdown_job_system();
  return (result != 0) ? result : g_tests.finish("render_prep_between_steps");
}
