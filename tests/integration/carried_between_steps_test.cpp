// Verifies that what a moving object carries stands where its meshes are drawn
// between two fixed steps (#1689): its lights, the camera of its scene capture
// and the plants of its foliage patch. They stood where the step ends, up to
// one step ahead, so a lamp lit from beside its own model and the shadows in
// its light shook round what cast them. So did the pose the editor marks a
// Camera's frustum at (#1693).
//
// A carrier slides and turns in one step. A mesh, a patch, four lights, a
// capture and a Camera ride on it in one and the same place, so at every moment
// of the step each has to follow from the matrix that render prep draws the
// mesh with, to the bit; which way the Camera looks, to rounding.

#include "../render_prep_harness.h"
#include "../test_harness.h"

#include "engine/core/job_system.h"
#include "engine/math/mat4.h"
#include "engine/math/quat.h"
#include "engine/math/vec3.h"
#include "engine/renderer/asset_database.h"
#include "engine/renderer/command_buffer.h"
#include "engine/renderer/mesh_loader.h"
#include "engine/runtime/camera_component_update.h"
#include "engine/runtime/render_prep_pipeline.h"
#include "engine/runtime/world.h"
#include "engine_frame_collect.h"

#include <array>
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

/// Which way each light points on the carrier.
constexpr Vec3 kAim(0.25F, -1.0F, 0.5F);

/// A World with one carrier and what rides on it, and what draws it.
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
  rt::Transform pose{};
  rt::Entity carrier = rt::kInvalidEntity;
  rt::Entity mesh = rt::kInvalidEntity;
  rt::Entity plants = rt::kInvalidEntity;
  rt::Entity camera = rt::kInvalidEntity;

  bool allocated() const noexcept {
    return (world != nullptr) && (database != nullptr) &&
           (registry != nullptr) && (context != nullptr) && (draws != nullptr);
  }
};

engine::content::AssetId register_unit_mesh(rd::AssetDatabase *database,
                                            rd::GpuMeshRegistry *registry) {
  rd::GpuMesh mesh{};
  mesh.vertexCount = 3U;
  mesh.boundsHalfExtents = Vec3(0.5F, 0.5F, 0.5F);
  const rd::MeshHandle handle = rd::register_gpu_mesh(registry, mesh);
  const char *path = "integration://carried-unit.mesh";
  const engine::content::AssetId id =
      engine::content::make_asset_id_from_path(path);
  if ((handle == rd::kInvalidMeshHandle) ||
      !rd::register_mesh_asset(database, id, path, handle)) {
    return engine::content::kInvalidAssetId;
  }
  return id;
}

/// Something new in the riders' place on the carrier.
rt::Entity add_rider(Stage &stage) noexcept {
  rt::Transform seat{};
  seat.position = Vec3(0.5F, 0.25F, -0.25F);
  seat.rotation = engine::math::from_axis_angle(
      engine::math::normalize(Vec3(1.0F, 2.0F, 0.5F)), 0.7F);
  seat.parentId = stage.world->persistent_id(stage.carrier);
  return stage.world->create_scene_object(seat);
}

bool add_lights(Stage &stage) noexcept {
  rt::World &world = *stage.world;
  rt::LightComponent sun{};
  sun.direction = kAim;
  rt::LightComponent lamp{};
  lamp.type = rt::LightType::Point;
  rt::SpotLightComponent spot{};
  spot.direction = kAim;
  return world.add_light_component(add_rider(stage), sun) &&
         world.add_light_component(add_rider(stage), lamp) &&
         world.add_point_light_component(add_rider(stage),
                                         rt::PointLightComponent{}) &&
         world.add_spot_light_component(add_rider(stage), spot);
}

/// Builds the carrier at `scale` with everything on it.
bool build(Stage &stage, const Vec3 &scale) noexcept {
  rd::clear_asset_database(stage.database.get());
  rt::MeshComponent mesh{};
  mesh.meshAssetId =
      register_unit_mesh(stage.database.get(), stage.registry.get());
  rt::FoliagePatchComponent plants{};
  plants.meshAssetIds[0] = mesh.meshAssetId;
  plants.instanceCount = 1U;
  rd::CameraState camera{};
  camera.position = Vec3(0.0F, 0.0F, 10.0F);
  camera.target = Vec3(0.0F, 0.0F, 0.0F);
  stage.view = rt::make_render_prep_view(camera, 1.0F);
  stage.world->end_frame_phase();
  stage.pose.position = Vec3(0.5F, 0.25F, 0.0F);
  stage.pose.scale = scale;
  stage.carrier = stage.world->create_scene_object(stage.pose);
  stage.mesh = add_rider(stage);
  stage.plants = add_rider(stage);
  stage.camera = add_rider(stage);
  return (mesh.meshAssetId != engine::content::kInvalidAssetId) &&
         stage.world->add_mesh_component(stage.mesh, mesh) &&
         stage.world->add_foliage_patch_component(stage.plants, plants) &&
         stage.world->add_camera_component(stage.camera,
                                           rt::CameraComponent{}) &&
         add_lights(stage) &&
         stage.world->add_scene_capture_component(add_rider(stage),
                                                  rt::SceneCaptureComponent{});
}

/// Render prep's draws at `alpha` of the way through the step.
bool draw(Stage &stage, float alpha) noexcept {
  return engine::tests::run_render_prep(stage.world.get(), stage.context.get(),
                                        stage.draws.get(), stage.database.get(),
                                        stage.registry.get(), stage.view, 256U,
                                        nullptr, nullptr, alpha);
}

/// The matrix the last draws hold for `entity`, or null.
const Mat4 *drawn_matrix(const Stage &stage, rt::Entity entity) noexcept {
  const rd::CommandBufferView draws = stage.draws->view();
  for (std::uint32_t i = 0U; i < draws.count; ++i) {
    if (draws.data[i].entity == entity.index) {
      return &draws.data[i].modelMatrix;
    }
  }
  return nullptr;
}

bool same(const Vec3 &a, const Vec3 &b) noexcept {
  return (a.x == b.x) && (a.y == b.y) && (a.z == b.z);
}

bool same(const Mat4 &a, const Mat4 &b) noexcept {
  bool equal = true;
  for (std::size_t i = 0U; i < 4U; ++i) {
    const Vec4 &p = a.columns[i];
    const Vec4 &q = b.columns[i];
    equal =
        equal && (p.x == q.x) && (p.y == q.y) && (p.z == q.z) && (p.w == q.w);
  }
  return equal;
}

Vec3 place_of(const Mat4 &matrix) noexcept {
  const Vec4 &place = matrix.columns[3];
  return Vec3(place.x, place.y, place.z);
}

/// EXPECTATION: every light shines from the mesh's place, the sun and the spot
/// along the direction as the mesh is turned.
void check_lights(const Stage &stage, const Mat4 &mesh, float alpha) noexcept {
  const rd::SceneLightData lights =
      engine::collect_scene_lights(*stage.world, alpha);
  const bool all = (lights.directionalLightCount == 1U) &&
                   (lights.pointLightCount == 2U) &&
                   (lights.spotLightCount == 1U);
  g_tests.check(all, "a sun, two lamps and a spot light are gathered");
  if (!all) {
    return;
  }
  const Vec3 aim = engine::math::transform_vector(mesh, kAim);
  g_tests.check(same(lights.directionalLights[0].direction, aim),
                "the sun is turned with its carrier");
  g_tests.check(same(lights.pointLights[0].position, place_of(mesh)) &&
                    same(lights.pointLights[1].position, place_of(mesh)),
                "both lamps are where the mesh is");
  g_tests.check(same(lights.spotLights[0].position, place_of(mesh)) &&
                    same(lights.spotLights[0].direction, aim),
                "the spot light is where the mesh is and points its way");
}

/// EXPECTATION: the capture looks from the mesh's place down its -z axis, its
/// +y axis up.
void check_capture(const Stage &stage, const Mat4 &mesh, float alpha) noexcept {
  using engine::math::normalize;
  using engine::math::transform_vector;
  rd::SceneCaptureRequest capture{};
  g_tests.check(
      engine::collect_scene_captures(*stage.world, alpha, &capture, 1U) == 1U,
      "the capture is gathered");
  const Vec3 ahead = normalize(transform_vector(mesh, Vec3(0.0F, 0.0F, -1.0F)));
  g_tests.check(same(capture.camera.position, place_of(mesh)) &&
                    same(capture.camera.target,
                         engine::math::add(place_of(mesh), ahead)) &&
                    same(capture.camera.up, normalize(transform_vector(
                                                mesh, Vec3(0.0F, 1.0F, 0.0F)))),
                "the capture looks from the mesh's place the way it is turned");
}

/// Some dozen roundings, each of 6e-8, of numbers about one.
constexpr float kRounding = 32.0F * 6.0e-8F;

bool close(const Vec3 &a, const Vec3 &b) noexcept {
  return engine::math::length(engine::math::sub(a, b)) <= kRounding;
}

/// EXPECTATION: the Camera is marked in the mesh's place, looking down its -z
/// axis with its +y axis up; below a stretched carrier, which leans the mesh's
/// axes and no view's, the place alone is the mesh's.
void check_camera(const Stage &stage, const Mat4 &mesh, float alpha) noexcept {
  using engine::math::normalize;
  using engine::math::transform_vector;
  rd::CameraState pose{};
  g_tests.check(
      rt::camera_component_pose(*stage.world, stage.camera, alpha, &pose) &&
          same(pose.position, place_of(mesh)),
      "the Camera is marked where the mesh is");
  const Vec3 &scale = stage.pose.scale;
  if ((std::fabs(scale.x) != std::fabs(scale.y)) ||
      (std::fabs(scale.y) != std::fabs(scale.z))) {
    return;
  }
  const Vec3 ahead = normalize(transform_vector(mesh, Vec3(0.0F, 0.0F, -1.0F)));
  g_tests.check(close(engine::math::sub(pose.target, pose.position), ahead) &&
                    close(pose.up, normalize(transform_vector(
                                       mesh, Vec3(0.0F, 1.0F, 0.0F)))),
                "the Camera is marked the way the mesh is turned");
}

/// Draws the stage at `alpha` and holds every rider to the mesh. The mesh's
/// matrix, or zero when it was not drawn.
Mat4 check_moment(Stage &stage, float alpha) noexcept {
  const Vec4 zero(0.0F, 0.0F, 0.0F, 0.0F);
  const Mat4 none(zero, zero, zero, zero);
  const bool drawn = draw(stage, alpha);
  const Mat4 *mesh = drawn ? drawn_matrix(stage, stage.mesh) : nullptr;
  const Mat4 *plants = drawn ? drawn_matrix(stage, stage.plants) : nullptr;
  g_tests.check((mesh != nullptr) && (plants != nullptr),
                "the mesh and the plants are drawn");
  if ((mesh == nullptr) || (plants == nullptr)) {
    return none;
  }
  // The patch's one plant stands at its origin in full size.
  g_tests.check(same(*plants, *mesh), "the plants stand where the mesh does");
  check_lights(stage, *mesh, alpha);
  check_capture(stage, *mesh, alpha);
  check_camera(stage, *mesh, alpha);
  return *mesh;
}

/// EXPECTATION: below any carrier the Camera's mark comes to the pose the game
/// looks from as the step ends, without a jump: a thousandth of a step before
/// it, by a thousandth of the step's half radian, which a stretched parent
/// makes a few times as much of.
void check_camera_arrives(const Stage &stage) noexcept {
  rd::CameraState late{};
  rd::CameraState end{};
  const bool posed =
      rt::camera_component_pose(*stage.world, stage.camera, 0.999F, &late) &&
      rt::camera_component_pose(*stage.world, stage.camera, 1.0F, &end);
  g_tests.check(
      posed &&
          (engine::math::length(engine::math::sub(late.target, end.target)) <=
           0.005F) &&
          (engine::math::length(engine::math::sub(late.up, end.up)) <= 0.005F),
      "the Camera's mark comes to its pose without a jump");
}

void run(const char *name, const Vec3 &scale) noexcept {
  Stage stage;
  if (!stage.allocated() || !build(stage, scale)) {
    g_tests.fail(name);
    return;
  }
  const int before = g_tests.failed();
  const Mat4 still = check_moment(stage, 1.0F);
  stage.world->begin_update_phase();
  stage.world->end_frame_phase();
  stage.pose.position = Vec3(1.0F, 0.0F, -0.5F);
  stage.pose.rotation =
      engine::math::from_axis_angle(Vec3(0.0F, 0.0F, 1.0F), 0.5F);
  g_tests.check(stage.world->add_transform(stage.carrier, stage.pose),
                "the carrier moves in the step");
  const Mat4 start = check_moment(stage, 0.0F);
  const Mat4 middle = check_moment(stage, 0.5F);
  const Mat4 late = check_moment(stage, 0.9F);
  const Mat4 end = check_moment(stage, 1.0F);
  check_camera_arrives(stage);
  g_tests.check(same(place_of(start), place_of(still)),
                "the step starts where the last one ended");
  g_tests.check(!same(middle, start) && !same(late, middle) && !same(end, late),
                "the mesh is drawn on its way");
  std::printf("%s: %d failed\n", name, g_tests.failed() - before);
}

/// EXPECTATION: on an object scaled to nothing, whose matrix has no direction
/// left, a light and a capture still point the way the object is turned.
void check_scaled_to_nothing() noexcept {
  Stage stage;
  if (!stage.allocated() || !build(stage, Vec3(0.0F, 0.0F, 0.0F)) ||
      !draw(stage, 1.0F)) {
    g_tests.fail("a stage scaled to nothing");
    return;
  }
  const rt::WorldTransform *seat =
      stage.world->get_world_transform_read_ptr(stage.mesh);
  const rd::SceneLightData lights =
      engine::collect_scene_lights(*stage.world, 1.0F);
  rd::SceneCaptureRequest capture{};
  const std::size_t captures =
      engine::collect_scene_captures(*stage.world, 1.0F, &capture, 1U);
  if ((seat == nullptr) || (lights.spotLightCount != 1U) || (captures != 1U)) {
    g_tests.fail("its light and its capture are gathered");
    return;
  }
  g_tests.check(same(lights.spotLights[0].direction,
                     engine::math::rotate_vector(kAim, seat->rotation)),
                "a light on an object scaled to nothing keeps its aim");
  g_tests.check(!same(capture.camera.target, capture.camera.position) &&
                    !same(capture.camera.up, Vec3()),
                "and a capture its view");
}

/// EXPECTATION: a light on an entity that has no transform shines from the
/// origin the way it was authored.
void check_without_transform() noexcept {
  std::unique_ptr<rt::World> world(new (std::nothrow) rt::World());
  rt::SpotLightComponent spot{};
  spot.direction = kAim;
  if ((world == nullptr) ||
      !world->add_spot_light_component(world->create_entity(), spot)) {
    g_tests.fail("a light without a transform");
    return;
  }
  const rd::SceneLightData lights = engine::collect_scene_lights(*world, 0.5F);
  g_tests.check((lights.spotLightCount == 1U) &&
                    same(lights.spotLights[0].position, Vec3()) &&
                    same(lights.spotLights[0].direction, kAim),
                "a light without a transform shines as authored");
}

} // namespace

int main() {
  if (!engine::core::initialize_job_system(0U)) {
    return 2;
  }
  run("a plain carrier", Vec3(1.0F, 1.0F, 1.0F));
  run("a stretched carrier", Vec3(3.0F, 1.0F, 0.5F));
  run("a mirrored carrier", Vec3(-1.0F, 1.0F, 1.0F));
  check_scaled_to_nothing();
  check_without_transform();
  engine::core::shutdown_job_system();
  return g_tests.finish("carried_between_steps");
}
