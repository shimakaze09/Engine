// What the Camera on a spring arm looks at (#1701). With something nearer to
// the arm's pivot than its Collision Radius, a low ceiling or a crate on top
// of a character, the arm has no length left and the camera stands on the
// pivot. It looked from there at the pivot, a view without a direction, and
// the whole picture was black. Now it looks the way the arm lies, whatever
// the arm's length is.
//
// An editor marks that Camera where the arm holds it (#1700). The pose it asks
// for was the object's own, as if there were no arm, so the frustum started at
// the pivot while the game looked from the arm's end.

#include "../test_harness.h"

#include "engine/math/mat4.h"
#include "engine/math/quat.h"
#include "engine/math/transform.h"
#include "engine/math/vec3.h"
#include "engine/renderer/camera.h"
#include "engine/runtime/camera_component_update.h"
#include "engine/runtime/camera_manager.h"
#include "engine/runtime/interpolated_transform.h"
#include "engine/runtime/spring_arm_update.h"
#include "engine/runtime/world.h"

#include <cmath>
#include <cstdint>
#include <cstdio>
#include <initializer_list>
#include <memory>
#include <new>

namespace {

namespace math = engine::math;
namespace rd = engine::renderer;
namespace rt = engine::runtime;

using engine::math::Vec3;

engine::tests::TestContext g_tests;

constexpr float kStep = 1.0F / 60.0F;
constexpr float kArmLength = 7.0F;

/// A Camera on a spring arm, and the World it is in.
struct Rig final {
  std::unique_ptr<rt::World> world{new (std::nothrow) rt::World()};
  rt::Entity camera = rt::kInvalidEntity;

  rt::SpringArmComponent &arm() const noexcept {
    return *world->get_spring_arm_ptr(camera);
  }
  rt::CameraComponent &lens() const noexcept {
    return *world->get_camera_component_ptr(camera);
  }
  /// The camera the arm publishes after an update `dt` seconds on.
  rt::CameraEntry published(float dt) const noexcept {
    world->begin_transform_phase();
    world->end_frame_phase();
    rt::update_spring_arm_cameras(*world, dt);
    const rt::CameraEntry *entry = world->camera_manager().active_camera();
    return (entry != nullptr) ? *entry : rt::CameraEntry{};
  }
};

/// Stands a rig at `place`, turned about its origin.
bool make_rig(const rt::Transform &place, Rig *out) noexcept {
  if (out->world == nullptr) {
    return false;
  }
  out->camera = out->world->create_scene_object(place);
  rt::SpringArmComponent arm{};
  arm.armLength = kArmLength;
  arm.offset = Vec3();
  return (out->camera != rt::kInvalidEntity) &&
         out->world->add_camera_component(out->camera, rt::CameraComponent{}) &&
         out->world->add_spring_arm(out->camera, arm);
}

/// What rounding leaves of the way to a point a metre ahead of an eye 100 m
/// off: half of 7.6e-6 m for each place, and the view matrix's dozen
/// roundings of products as large.
constexpr float kRounding = 1.0e-4F;

/// Whether what is a metre `ahead` of the camera is in the middle of its
/// picture. A view without a direction shows nothing anywhere.
bool sees_ahead(const rt::CameraEntry &camera, const Vec3 &ahead) noexcept {
  const math::Mat4 view =
      math::look_at(camera.position, camera.target, camera.up);
  const Vec3 seen =
      math::transform_point(view, math::add(camera.position, ahead));
  return math::length(math::sub(seen, Vec3(0.0F, 0.0F, -1.0F))) <= kRounding;
}

/// EXPECTATION: with an arm of any length, none too, the camera sees what
/// lies ahead of the pivot in the middle of its picture.
void check_every_length() noexcept {
  rt::Transform place{};
  place.position = Vec3(100.0F, 40.0F, -80.0F);
  place.rotation = math::normalize(math::Quat(-0.2F, 0.6F, 0.1F, 0.7F));
  const Vec3 ahead =
      math::rotate_vector(Vec3(0.0F, 0.0F, -1.0F), place.rotation);
  for (const float length :
       {0.0F, 0.001F, 0.02F, 0.3F, 0.999F, 1.0F, 1.5F, kArmLength}) {
    Rig rig{};
    if (!make_rig(place, &rig)) {
      g_tests.fail("a rig far off");
      return;
    }
    rig.arm().armLength = length;
    char text[96] = {};
    std::snprintf(text, sizeof(text), "at the end of an arm of %.3f m",
                  static_cast<double>(length));
    g_tests.check(sees_ahead(rig.published(kStep), ahead), text);
  }
}

/// EXPECTATION: what the camera looks at does not jump as the arm shortens
/// past a metre, where it stops being the pivot.
void check_no_jump() noexcept {
  Rig rig{};
  if (!make_rig(rt::Transform{}, &rig)) {
    g_tests.fail("a rig");
    return;
  }
  rig.arm().currentLength = 1.0F;
  rig.arm().armLength = 1.0F;
  const rt::CameraEntry at = rig.published(0.0F);
  constexpr float kLess = 1.0F / 1024.0F;
  rig.arm().currentLength = 1.0F - kLess;
  const rt::CameraEntry nearer = rig.published(0.0F);
  g_tests.check((at.position.z - nearer.position.z) == kLess,
                "the arm is a little shorter");
  g_tests.check(math::length(math::sub(at.target, nearer.target)) <=
                    (kLess + kRounding),
                "its camera looks at a point as little nearer");
}

/// EXPECTATION: a ceiling closer to the pivot than the arm's Collision
/// Radius leaves the arm no length; the camera stands on the pivot and still
/// sees what lies ahead, and does all the way out once the ceiling is gone.
void check_no_room() noexcept {
  const Vec3 ahead(0.0F, 0.0F, -1.0F);
  Rig rig{};
  rt::Transform above{};
  above.position = Vec3(0.0F, 0.7F, 0.0F);
  if (!make_rig(rt::Transform{}, &rig)) {
    g_tests.fail("a rig");
    return;
  }
  g_tests.check(sees_ahead(rig.published(kStep), ahead),
                "in the open the camera sees what lies ahead");
  const rt::Entity ceiling = rig.world->create_scene_object(above);
  rt::Collider slab{};
  slab.halfExtents = Vec3(4.0F, 0.5F, 4.0F);
  g_tests.check((ceiling != rt::kInvalidEntity) &&
                    rig.world->add_collider(ceiling, slab),
                "a ceiling comes down to 0.2 m above the pivot");
  const rt::CameraEntry under = rig.published(kStep);
  g_tests.check((rig.arm().currentLength == 0.0F) &&
                    (math::length(under.position) == 0.0F),
                "the arm has no length left");
  g_tests.check(sees_ahead(under, ahead),
                "under the ceiling the camera sees what lies ahead");
  g_tests.check(rig.world->remove_collider(ceiling), "the ceiling goes");
  bool seen = true;
  for (int step = 0; step < 120; ++step) {
    seen = seen && sees_ahead(rig.published(kStep), ahead);
  }
  g_tests.check(seen, "it does all the way out");
  g_tests.check(rig.arm().currentLength > (0.99F * kArmLength),
                "and the arm is out again");
}

/// EXPECTATION: an arm of a negative length, which a script can give, holds
/// the camera before its object and turned back to it.
void check_arm_in_front() noexcept {
  Rig rig{};
  if (!make_rig(rt::Transform{}, &rig)) {
    g_tests.fail("a rig");
    return;
  }
  rig.arm().armLength = -0.5F;
  const rt::CameraEntry camera = rig.published(kStep);
  g_tests.check((camera.position.z == -0.5F) &&
                    sees_ahead(camera, Vec3(0.0F, 0.0F, 1.0F)),
                "an arm to the front looks back at its object");
}

/// A tilted, stretched and mirrored place in the World.
rt::Transform crooked_place() noexcept {
  rt::Transform place{};
  place.position = Vec3(2.0F, 1.0F, -3.0F);
  place.rotation = math::normalize(math::Quat(-0.2F, 0.6F, 0.1F, 0.7F));
  place.scale = Vec3(-1.5F, 2.0F, 0.5F);
  return place;
}

/// Stands a rig at `place` whose pivot is off its origin and whose lens has
/// nothing a new Camera has.
bool make_crooked_rig(const rt::Transform &place, Rig *out) noexcept {
  if (!make_rig(place, out)) {
    return false;
  }
  out->arm().offset = Vec3(0.25F, 1.0F, -0.5F);
  rt::CameraComponent &lens = out->lens();
  lens.projection =
      static_cast<std::uint32_t>(rt::CameraProjection::Orthographic);
  lens.fovRadians = 0.7F;
  lens.orthographicSize = 3.0F;
  lens.nearPlane = 0.2F;
  lens.farPlane = 60.0F;
  lens.cullingMask = 5U;
  lens.overlayMask = 8U;
  return true;
}

bool same(const Vec3 &a, const Vec3 &b) noexcept {
  return (a.x == b.x) && (a.y == b.y) && (a.z == b.z);
}

/// Whether both cameras show the same, to the bit.
bool same_camera(const rd::CameraState &a, const rd::CameraState &b) noexcept {
  return same(a.position, b.position) && same(a.target, b.target) &&
         same(a.up, b.up) && (a.projection == b.projection) &&
         (a.fovRadians == b.fovRadians) &&
         (a.orthographicSize == b.orthographicSize) &&
         (a.nearPlane == b.nearPlane) && (a.farPlane == b.farPlane) &&
         (a.cullingMask == b.cullingMask) && (a.overlayMask == b.overlayMask);
}

/// Whether a published camera has the lens and the layers of `lens`.
bool shown_with(const rt::CameraEntry &shown,
                const rt::CameraComponent &lens) noexcept {
  return (shown.projection == lens.projection) &&
         (shown.fovRadians == lens.fovRadians) &&
         (shown.orthographicSize == lens.orthographicSize) &&
         (shown.nearPlane == lens.nearPlane) &&
         (shown.farPlane == lens.farPlane) &&
         (shown.cullingMask == lens.cullingMask) &&
         (shown.overlayMask == lens.overlayMask);
}

/// Whether the rig's Camera, updated once more, is marked as it is published.
bool marked_as_published(const Rig &rig) noexcept {
  const rd::CameraState shown = rt::camera_state_of(rig.published(kStep));
  rd::CameraState mark{};
  return rt::camera_component_pose(*rig.world, rig.camera, 1.0F, &mark) &&
         same_camera(mark, shown);
}

/// Puts a box half a metre wide each way round `place` into the rig's World.
rt::Entity add_box(const Rig &rig, const Vec3 &place) noexcept {
  rt::Transform pose{};
  pose.position = place;
  const rt::Entity box = rig.world->create_scene_object(pose);
  return ((box != rt::kInvalidEntity) &&
          rig.world->add_collider(box, rt::Collider{}))
             ? box
             : rt::kInvalidEntity;
}

/// EXPECTATION: a Camera is marked where its arm holds it, as long as the arm
/// is then.
void check_mark_goes_by_arm() noexcept {
  Rig rig{};
  if (!make_crooked_rig(crooked_place(), &rig)) {
    g_tests.fail("a crooked rig");
    return;
  }
  g_tests.check(marked_as_published(rig) &&
                    (rig.arm().currentLength == kArmLength),
                "in the open the mark is at the arm's end");
  const rt::CameraEntry open = rig.published(0.0F);
  g_tests.check(shown_with(open, rig.lens()),
                "the camera is shown with its own lens and layers");
  const rt::Entity wall =
      add_box(rig, math::lerp(open.target, open.position, 0.5F));
  g_tests.check((wall != rt::kInvalidEntity) && marked_as_published(rig) &&
                    (rig.arm().currentLength < (0.5F * kArmLength)),
                "before a wall it is as far in as the arm");
  const float before = rig.arm().currentLength;
  g_tests.check(rig.world->remove_collider(wall) && marked_as_published(rig) &&
                    (rig.arm().currentLength > before) &&
                    (rig.arm().currentLength < kArmLength),
                "on the way out it is as far out");
  g_tests.check((add_box(rig, open.target) != rt::kInvalidEntity) &&
                    marked_as_published(rig) &&
                    (rig.arm().currentLength == 0.0F),
                "with no room left it is at the pivot, looking the same way");
}

/// EXPECTATION: with its Camera off an arm stands nowhere, and the Camera is
/// marked where switching it on shows it: before the wall in its way.
void check_mark_with_camera_off() noexcept {
  Rig rig{};
  if (!make_crooked_rig(crooked_place(), &rig)) {
    g_tests.fail("a crooked rig");
    return;
  }
  const rt::CameraEntry open = rig.published(kStep);
  g_tests.check(add_box(rig, math::lerp(open.target, open.position, 0.5F)) !=
                    rt::kInvalidEntity,
                "a wall is in the arm's way");
  rig.lens().active = false;
  static_cast<void>(rig.published(kStep));
  rd::CameraState mark{};
  g_tests.check(
      (rig.arm().currentLength == math::kSpringArmNotPlaced) &&
          (rig.world->camera_manager().camera_count() == 0U) &&
          rt::camera_component_pose(*rig.world, rig.camera, 1.0F, &mark),
      "a Camera that is off is marked");
  rig.lens().active = true;
  g_tests.check(same_camera(mark, rt::camera_state_of(rig.published(kStep))) &&
                    (rig.arm().currentLength < (0.5F * kArmLength)),
                "switched on it is shown where it was marked");
}

/// EXPECTATION: between two steps a Camera is marked where a rig has it that
/// stands where the object is drawn: the arm moves and turns with the object,
/// and its camera stays level.
void check_mark_between_steps() noexcept {
  Rig rig{};
  if (!make_crooked_rig(crooked_place(), &rig)) {
    g_tests.fail("a crooked rig");
    return;
  }
  static_cast<void>(rig.published(kStep));
  rig.world->begin_update_phase();
  rig.world->end_frame_phase();
  rt::Transform there = crooked_place();
  there.position = Vec3(2.5F, 1.25F, -2.5F);
  there.rotation = math::mul(
      math::from_axis_angle(Vec3(0.0F, 1.0F, 0.0F), 0.4F), there.rotation);
  g_tests.check(rig.world->add_transform(rig.camera, there),
                "the rig moves and turns in the step");
  static_cast<void>(rig.published(kStep));
  const rt::WorldTransform *step =
      rig.world->get_world_transform_read_ptr(rig.camera);
  if (step == nullptr) {
    g_tests.fail("the rig has a place");
    return;
  }
  for (const float alpha : {0.0F, 0.25F, 0.9F}) {
    rt::Transform drawn{};
    Rig still{};
    const bool stands =
        math::decompose_trs(
            rt::interpolated_world_matrix(*rig.world, rig.camera, *step, alpha),
            &drawn.position, &drawn.rotation, &drawn.scale) &&
        make_crooked_rig(drawn, &still);
    g_tests.check(stands, "a rig stands where the object is drawn");
    if (!stands) {
      return;
    }
    const rt::CameraEntry shown = still.published(kStep);
    rd::CameraState mark{};
    g_tests.check(
        rt::camera_component_pose(*rig.world, rig.camera, alpha, &mark) &&
            (math::length(math::sub(mark.position, shown.position)) <=
             kRounding) &&
            (math::length(math::sub(mark.target, shown.target)) <= kRounding),
        "the mark is where that rig has its camera");
    g_tests.check(same(mark.up, Vec3(0.0F, 1.0F, 0.0F)), "and it is level");
  }
}

} // namespace

int main() {
  check_every_length();
  check_no_jump();
  check_no_room();
  check_arm_in_front();
  check_mark_goes_by_arm();
  check_mark_with_camera_off();
  check_mark_between_steps();
  return g_tests.finish("spring_arm_view");
}
