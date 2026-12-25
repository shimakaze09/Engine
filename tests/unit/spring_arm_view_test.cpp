// What the Camera on a spring arm looks at (#1701). With something nearer to
// the arm's pivot than its Collision Radius, a low ceiling or a crate on top
// of a character, the arm has no length left and the camera stands on the
// pivot. It looked from there at the pivot, a view without a direction, and
// the whole picture was black. Now it looks the way the arm lies, whatever
// the arm's length is.

#include "../test_harness.h"

#include "engine/math/mat4.h"
#include "engine/math/quat.h"
#include "engine/math/transform.h"
#include "engine/math/vec3.h"
#include "engine/runtime/camera_manager.h"
#include "engine/runtime/spring_arm_update.h"
#include "engine/runtime/world.h"

#include <cmath>
#include <cstdio>
#include <initializer_list>
#include <memory>
#include <new>

namespace {

namespace math = engine::math;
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

} // namespace

int main() {
  check_every_length();
  check_no_jump();
  check_no_room();
  check_arm_in_front();
  return g_tests.finish("spring_arm_view");
}
