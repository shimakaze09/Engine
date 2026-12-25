// Verifies what goes by an object's own rotation below mirrored parents
// (#1690). A mirrored parent turns the rotations of its children the other way
// round. The World left that out, so the rotation it gave for an object below
// one did not belong to the object's matrix, and the camera, the spring arm
// and the emitter there pointed somewhere else than the model beside them.
//
// Three objects hang below each other, each moved, turned and scaled alike
// along its axes, the upper two mirrored in every way there is. What the World
// says of the lowest, and where its camera, the camera on its spring arm, its
// scene capture and its light point, is held to the product of the three
// matrices, which is made here.

#include "../test_harness.h"

#include "engine/math/mat4.h"
#include "engine/math/quat.h"
#include "engine/math/transform.h"
#include "engine/math/vec3.h"
#include "engine/physics/physics_types.h"
#include "engine/renderer/camera.h"
#include "engine/renderer/command_buffer.h"
#include "engine/runtime/camera_component_update.h"
#include "engine/runtime/camera_manager.h"
#include "engine/runtime/light_pose.h"
#include "engine/runtime/spring_arm_update.h"
#include "engine/runtime/world.h"
#include "engine_frame_collect.h"

#include <array>
#include <cmath>
#include <cstddef>
#include <cstdio>
#include <memory>
#include <new>

namespace {

namespace math = engine::math;
namespace rt = engine::runtime;
using engine::math::Mat4;
using engine::math::Vec3;

engine::tests::TestContext g_tests;

/// For each of the matrices and quaternions multiplied here, a few units in
/// the last place of coordinates below 16.
constexpr float kRounding = 2.0e-5F;

constexpr Vec3 kAhead(0.0F, 0.0F, -1.0F);
constexpr Vec3 kUp(0.0F, 1.0F, 0.0F);
/// The light's aim on its object, and the spring arm's.
constexpr Vec3 kAim(0.25F, -1.0F, 0.5F);
constexpr Vec3 kArmOffset(0.25F, 1.0F, -0.5F);
constexpr float kArmLength = 3.0F;

/// Three objects below each other, the last of which carries a camera, a scene
/// capture and a light.
struct Chain final {
  std::array<rt::Transform, 3> links{};
  std::array<rt::Entity, 3> objects{};
};

/// `size` along each axis, negative along those whose bits `axes` holds.
Vec3 mirrored(float size, unsigned axes) noexcept {
  return Vec3(((axes & 1U) != 0U) ? -size : size,
              ((axes & 2U) != 0U) ? -size : size,
              ((axes & 4U) != 0U) ? -size : size);
}

rt::Transform link(const Vec3 &position, const Vec3 &axis,
                   float turn) noexcept {
  rt::Transform transform{};
  transform.position = position;
  transform.rotation = math::from_axis_angle(math::normalize(axis), turn);
  return transform;
}

bool build(rt::World &world, Chain *chain) noexcept {
  chain->links = {
      link(Vec3(1.0F, 2.0F, 3.0F), Vec3(1.0F, 2.0F, 3.0F), 0.7F),
      link(Vec3(-1.0F, 0.5F, 2.0F), Vec3(2.0F, -1.0F, 0.5F), 1.1F),
      link(Vec3(0.5F, 1.0F, -1.0F), Vec3(-1.0F, 1.0F, 2.0F), -0.9F)};
  chain->links[2].scale = Vec3(1.5F, 1.5F, 1.5F);
  for (std::size_t i = 0U; i < chain->links.size(); ++i) {
    if (i > 0U) {
      chain->links[i].parentId = world.persistent_id(chain->objects[i - 1U]);
    }
    chain->objects[i] = world.create_scene_object(chain->links[i]);
    if (chain->objects[i] == rt::kInvalidEntity) {
      return false;
    }
  }
  const rt::Entity object = chain->objects[2];
  return world.add_camera_component(object, rt::CameraComponent{}) &&
         world.add_scene_capture_component(object, rt::SceneCaptureComponent{});
}

/// Mirrors the upper two objects as told and brings the World up to date.
bool place(rt::World &world, Chain *chain, unsigned first,
           unsigned second) noexcept {
  chain->links[0].scale = mirrored(2.0F, first);
  chain->links[1].scale = mirrored(0.5F, second);
  const bool placed = world.add_transform(chain->objects[0], chain->links[0]) &&
                      world.add_transform(chain->objects[1], chain->links[1]);
  world.begin_transform_phase();
  world.end_frame_phase();
  return placed;
}

Mat4 product(const Chain &chain) noexcept {
  Mat4 matrix = math::identity();
  for (const rt::Transform &link : chain.links) {
    matrix = math::mul(
        matrix, math::compose_trs(link.position, link.rotation, link.scale));
  }
  return matrix;
}

bool near(const Vec3 &a, const Vec3 &b) noexcept {
  return math::length(math::sub(a, b)) <= kRounding;
}

bool near(const Mat4 &a, const Mat4 &b) noexcept {
  bool same = true;
  for (std::size_t i = 0U; i < 4U; ++i) {
    const math::Vec4 &p = a.columns[i];
    const math::Vec4 &q = b.columns[i];
    same = same && near(Vec3(p.x, p.y, p.z), Vec3(q.x, q.y, q.z));
  }
  return same;
}

/// `direction` on an object with this matrix, in the world.
Vec3 on(const Mat4 &matrix, const Vec3 &direction) noexcept {
  return math::normalize(math::transform_vector(matrix, direction));
}

/// Whether a view from `position` to `target` is one from the object's place
/// along its -z axis with its +y axis up.
bool looks_along(const Mat4 &matrix, const Vec3 &position, const Vec3 &target,
                 const Vec3 &up) noexcept {
  return near(position, math::transform_point(matrix, Vec3())) &&
         near(math::normalize(math::sub(target, position)),
              on(matrix, kAhead)) &&
         near(math::normalize(up), on(matrix, kUp));
}

/// EXPECTATION: position, rotation and scale make up the object's matrix, as
/// the World has them and as physics gets them.
void check_pose(const rt::World &world, rt::Entity object,
                const Mat4 &matrix) noexcept {
  const rt::WorldTransform *placed = world.get_world_transform_read_ptr(object);
  engine::physics::PhysicsTransform body{};
  if ((placed == nullptr) || !world.get_physics_transform(object, &body)) {
    g_tests.fail("the object has a pose");
    return;
  }
  g_tests.check(near(placed->matrix, matrix) &&
                    near(math::compose_trs(placed->position, placed->rotation,
                                           placed->scale),
                         matrix),
                "the World's rotation belongs to the matrix");
  g_tests.check(
      near(body.matrix, matrix) &&
          near(math::compose_trs(body.position, body.rotation, body.scale),
               matrix),
      "the rotation physics gets belongs to the matrix");
}

/// EXPECTATION: the object's camera, the one its gizmo shows, its scene capture
/// and its light point the way a model in their place does.
void check_views(rt::World &world, rt::Entity object,
                 const Mat4 &matrix) noexcept {
  rt::update_persistent_cameras(world, 1.0F);
  const rt::CameraEntry *drawn = world.camera_manager().active_camera();
  g_tests.check((drawn != nullptr) && looks_along(matrix, drawn->position,
                                                  drawn->target, drawn->up),
                "the camera looks the way its model points");
  engine::renderer::CameraState shown{};
  g_tests.check(rt::camera_component_pose(world, object, 1.0F, &shown) &&
                    looks_along(matrix, shown.position, shown.target, shown.up),
                "the camera's gizmo shows that view");
  engine::renderer::SceneCaptureRequest capture{};
  g_tests.check(
      (engine::collect_scene_captures(world, 1.0F, &capture, 1U) == 1U) &&
          looks_along(matrix, capture.camera.position, capture.camera.target,
                      capture.camera.up),
      "the scene capture looks the way its model points");
  const rt::LightPose light = rt::light_world_pose(world, object, kAim, 1.0F);
  g_tests.check(near(light.position, math::transform_point(matrix, Vec3())) &&
                    near(math::normalize(light.direction), on(matrix, kAim)),
                "the light shines the way its model points");
}

/// EXPECTATION: a spring arm holds its camera behind its object, along the +z
/// axis of a model in its place, and turns about a point fixed to that model.
void check_arm(rt::World &world, rt::Entity object,
               const Mat4 &matrix) noexcept {
  rt::SpringArmComponent arm{};
  arm.armLength = kArmLength;
  arm.currentLength = kArmLength;
  arm.offset = kArmOffset;
  arm.collisionEnabled = false;
  if (!world.add_spring_arm(object, arm)) {
    g_tests.fail("the object takes a spring arm");
    return;
  }
  rt::update_spring_arm_cameras(world, 1.0F);
  const Vec3 pivot = math::transform_point(matrix, kArmOffset);
  const Vec3 back = math::mul(on(matrix, kAhead), -kArmLength);
  const rt::CameraEntry *drawn = world.camera_manager().active_camera();
  g_tests.check((drawn != nullptr) && near(drawn->target, pivot) &&
                    near(drawn->position, math::add(pivot, back)),
                "the spring arm trails behind its model");
  g_tests.check(world.remove_spring_arm(object), "the arm comes off again");
}

void check_mirrors() noexcept {
  std::unique_ptr<rt::World> world(new (std::nothrow) rt::World());
  Chain chain{};
  if ((world == nullptr) || !build(*world, &chain)) {
    g_tests.fail("three objects below each other");
    return;
  }
  for (unsigned first = 0U; first < 8U; ++first) {
    for (unsigned second = 0U; second < 8U; ++second) {
      const int before = g_tests.failed();
      g_tests.check(place(*world, &chain, first, second),
                    "the objects are mirrored");
      const Mat4 matrix = product(chain);
      check_pose(*world, chain.objects[2], matrix);
      check_views(*world, chain.objects[2], matrix);
      check_arm(*world, chain.objects[2], matrix);
      if (g_tests.failed() != before) {
        std::printf("with the axes %u of the first object and %u of the second "
                    "mirrored: %d failed\n",
                    first, second, g_tests.failed() - before);
      }
    }
  }
}

/// EXPECTATION: a camera below a parent that is stretched, not mirrored, looks
/// down as far as it is turned, though a mesh in its place is sheared: in a
/// figure 1.8 times as tall as wide the view goes by the angle a script gives.
void check_stretched_parent() noexcept {
  std::unique_ptr<rt::World> world(new (std::nothrow) rt::World());
  if (world == nullptr) {
    g_tests.fail("a World");
    return;
  }
  rt::Transform figure{};
  figure.scale = Vec3(1.0F, 1.8F, 1.0F);
  rt::Transform head{};
  head.rotation = math::from_axis_angle(Vec3(1.0F, 0.0F, 0.0F), -0.5F);
  head.parentId = world->persistent_id(world->create_scene_object(figure));
  const rt::Entity object = world->create_scene_object(head);
  const bool added = world->add_camera_component(object, rt::CameraComponent{});
  world->begin_transform_phase();
  world->end_frame_phase();
  engine::renderer::CameraState view{};
  const Vec3 down(0.0F, -std::sin(0.5F), -std::cos(0.5F));
  g_tests.check(added &&
                    rt::camera_component_pose(*world, object, 1.0F, &view) &&
                    near(math::sub(view.target, view.position), down),
                "a stretched parent leaves the angle of a view alone");
}

} // namespace

int main() {
  check_mirrors();
  check_stretched_parent();
  return g_tests.finish("mirrored_carrier");
}
