// What a picture can be taken with, and the nearest to what it cannot
// (#1703). A Camera whose far plane lay before its near one, whose near
// plane lay behind the eye or whose orthographic view had no height showed
// black, and one opened past a half turn a picture turned over: the World
// took any value, and the camera manager, the scripts and the renderer each
// had a rule of their own. Now one rule in math says which lens works, and
// brings another to the nearest that does, which here is checked value by
// value and then over every combination of a grid of them, together with the
// Camera's and the Spring Arm's own values.

#include "engine/math/camera_lens.h"
#include "engine/math/world_component_types.h"

#include "../test_harness.h"

#include <array>
#include <bit>
#include <cstdint>
#include <initializer_list>
#include <limits>

namespace {

namespace math = engine::math;

using math::CameraComponent;
using math::CameraLens;
using math::SpringArmComponent;

engine::tests::TestContext g_tests;

constexpr float kNaN = std::numeric_limits<float>::quiet_NaN();
constexpr float kInfinity = std::numeric_limits<float>::infinity();
constexpr float kDegree = math::kDetPi / 180.0F;
constexpr std::uint32_t kPerspective = 0U;
constexpr std::uint32_t kOrthographic = 1U;

/// Whether two lenses are the same to the bit, NaNs among them.
bool same(const CameraLens &a, const CameraLens &b) noexcept {
  using Bits = std::array<std::uint32_t, 5>;
  static_assert(sizeof(CameraLens) == sizeof(Bits));
  return std::bit_cast<Bits>(a) == std::bit_cast<Bits>(b);
}

CameraLens lens(std::uint32_t projection, float fov, float size,
                float nearPlane, float farPlane) noexcept {
  return {projection, fov, size, nearPlane, farPlane};
}

struct Case final {
  const char *name;
  CameraLens given;
  CameraLens kept;
};

/// EXPECTATION: each value no picture can be taken with goes to the nearest
/// that one can, and the ones beside it stay.
void check_nearest_of_each() noexcept {
  const Case cases[] = {
      {"a far plane before the near one",
       lens(kPerspective, 1.0F, 5.0F, 0.1F, 0.05F),
       lens(kPerspective, 1.0F, 5.0F, 0.1F, 0.1F + 0.001F)},
      {"a far plane at the near one",
       lens(kPerspective, 1.0F, 5.0F, 0.1F, 0.1F),
       lens(kPerspective, 1.0F, 5.0F, 0.1F, 0.1F + 0.001F)},
      {"a near plane moved past the far one",
       lens(kPerspective, 1.0F, 5.0F, 100.0F, 60.0F),
       lens(kPerspective, 1.0F, 5.0F, 100.0F, 100.0F + (100.0F * 0.001F))},
      {"a near plane at the eye", lens(kPerspective, 1.0F, 5.0F, 0.0F, 100.0F),
       lens(kPerspective, 1.0F, 5.0F, 0.001F, 100.0F)},
      {"both planes behind the eye",
       lens(kPerspective, 1.0F, 5.0F, -1.0F, -2.0F),
       lens(kPerspective, 1.0F, 5.0F, 0.001F, 0.001F + 0.001F)},
      {"an angle of none", lens(kPerspective, 0.0F, 5.0F, 0.1F, 100.0F),
       lens(kPerspective, kDegree, 5.0F, 0.1F, 100.0F)},
      {"a negative angle", lens(kPerspective, -1.0F, 5.0F, 0.1F, 100.0F),
       lens(kPerspective, kDegree, 5.0F, 0.1F, 100.0F)},
      {"a half turn", lens(kPerspective, math::kDetPi, 5.0F, 0.1F, 100.0F),
       lens(kPerspective, 179.0F * kDegree, 5.0F, 0.1F, 100.0F)},
      {"more than a half turn", lens(kPerspective, 3.5F, 5.0F, 0.1F, 100.0F),
       lens(kPerspective, 179.0F * kDegree, 5.0F, 0.1F, 100.0F)},
      {"an orthographic view of no height",
       lens(kOrthographic, 1.0F, 0.0F, 0.1F, 100.0F),
       lens(kOrthographic, 1.0F, 0.01F, 0.1F, 100.0F)},
      {"one of a negative height",
       lens(kOrthographic, 1.0F, -2.0F, 0.1F, 100.0F),
       lens(kOrthographic, 1.0F, 0.01F, 0.1F, 100.0F)},
  };
  for (const Case &c : cases) {
    g_tests.check(!math::camera_lens_is_valid(c.given) &&
                      same(math::nearest_valid_lens(c.given), c.kept) &&
                      math::camera_lens_is_valid(c.kept),
                  c.name);
  }
}

/// EXPECTATION: a value the projection does not use says nothing about the
/// picture, so it is neither refused nor changed.
void check_unused_values() noexcept {
  for (const CameraLens &unused :
       {lens(kPerspective, 1.0F, -2.0F, 0.1F, 100.0F),
        lens(kOrthographic, 0.0F, 5.0F, 0.1F, 100.0F),
        lens(kOrthographic, 7.0F, 5.0F, 0.1F, 100.0F)}) {
    g_tests.check(math::camera_lens_is_valid(unused) &&
                      same(math::nearest_valid_lens(unused), unused),
                  "the other projection's value is left alone");
  }
}

/// EXPECTATION: whatever the finite values, the nearest lens is one that
/// works, is its own nearest, and is the lens itself where that worked.
void check_every_combination() noexcept {
  constexpr float kValues[] = {-1.0e30F,   -2.0F,    -1.0e-30F, -0.0F,
                               0.0F,       1.0e-30F, 1.0e-4F,   0.001F,
                               0.1F,       1.0F,     3.14F,     3.1415925F,
                               3.1415927F, 100.0F,   1.0e6F,    1.0e30F};
  int worked = 0;
  int brought = 0;
  bool allWork = true;
  bool settled = true;
  bool untouched = true;
  for (const std::uint32_t projection : {kPerspective, kOrthographic}) {
    for (const float angleOrSize : kValues) {
      for (const float nearPlane : kValues) {
        for (const float farPlane : kValues) {
          const CameraLens given =
              lens(projection, angleOrSize, angleOrSize, nearPlane, farPlane);
          const CameraLens kept = math::nearest_valid_lens(given);
          allWork = allWork && math::camera_lens_is_valid(kept);
          settled = settled && same(math::nearest_valid_lens(kept), kept);
          if (math::camera_lens_is_valid(given)) {
            ++worked;
            untouched = untouched && same(kept, given);
          } else {
            ++brought;
            untouched = untouched && !same(kept, given);
          }
        }
      }
    }
  }
  g_tests.check((worked > 0) && (brought > 0), "the grid holds both kinds");
  g_tests.check(allWork, "the nearest lens to any finite one works");
  g_tests.check(settled, "and is its own nearest");
  g_tests.check(untouched, "and only a lens that did not work is changed");
}

/// EXPECTATION: there is no nearest to a value that is not finite, nor to a
/// projection this build does not know: both are refused as they are.
void check_refused() noexcept {
  for (const float bad : {kNaN, kInfinity, -kInfinity}) {
    for (const std::uint32_t projection : {kPerspective, kOrthographic}) {
      for (const CameraLens &given :
           {lens(projection, bad, 5.0F, 0.1F, 100.0F),
            lens(projection, 1.0F, bad, 0.1F, 100.0F),
            lens(projection, 1.0F, 5.0F, bad, 100.0F),
            lens(projection, 1.0F, 5.0F, 0.1F, bad)}) {
        g_tests.check(!math::camera_lens_is_valid(given) &&
                          same(math::nearest_valid_lens(given), given),
                      "a value that is not finite is refused as it is");
      }
    }
  }
  const CameraLens unknown =
      lens(math::kCameraProjectionCount, 1.0F, 5.0F, 0.1F, 100.0F);
  g_tests.check(
      !math::camera_lens_is_valid(unknown) &&
          !math::camera_lens_is_valid(math::nearest_valid_lens(unknown)),
      "a projection this build does not know is refused");
}

/// A Camera each of whose values is its own.
CameraComponent own_camera() noexcept {
  CameraComponent camera{};
  camera.fovRadians = 1.25F;
  camera.orthographicSize = 3.0F;
  camera.nearPlane = 0.5F;
  camera.farPlane = 60.0F;
  camera.priority = -4.0F;
  camera.blendSpeed = 2.0F;
  camera.active = false;
  camera.cullingMask = 5U;
  return camera;
}

/// EXPECTATION: a Camera is held to its lens and to a blend speed of 0 or
/// more, and nothing else about it changes.
void check_camera() noexcept {
  const CameraComponent camera = own_camera();
  g_tests.check(same(math::lens_of(camera),
                     lens(kPerspective, 1.25F, 3.0F, 0.5F, 60.0F)) &&
                    math::camera_is_valid(camera),
                "a Camera's lens is its own values");
  CameraComponent wrong = camera;
  wrong.fovRadians = 4.0F;
  wrong.nearPlane = -0.5F;
  wrong.farPlane = 0.0F;
  wrong.blendSpeed = -2.0F;
  const CameraComponent kept = math::nearest_valid_camera(wrong);
  g_tests.check(!math::camera_is_valid(wrong) && math::camera_is_valid(kept),
                "a Camera nothing can be seen with is brought to one it can");
  g_tests.check(same(math::lens_of(kept),
                     math::nearest_valid_lens(math::lens_of(wrong))) &&
                    (kept.blendSpeed == 0.0F),
                "its lens and its blend speed to the nearest");
  g_tests.check((kept.priority == camera.priority) &&
                    (kept.active == camera.active) &&
                    (kept.cullingMask == camera.cullingMask) &&
                    (kept.overlayMask == camera.overlayMask),
                "and nothing else");
  CameraComponent cut = camera;
  cut.blendSpeed = 0.0F;
  g_tests.check(math::camera_is_valid(cut), "a blend speed of 0 is one");
  for (float CameraComponent::*const value :
       {&CameraComponent::priority, &CameraComponent::blendSpeed}) {
    for (const float bad : {kNaN, kInfinity, -kInfinity}) {
      CameraComponent unusable = camera;
      unusable.*value = bad;
      g_tests.check(
          !math::camera_is_valid(math::nearest_valid_camera(unusable)),
          "a priority or blend speed that is not finite is refused");
    }
  }
}

/// One value of a Camera that alone keeps it from being shown.
struct Unusable final {
  std::uint32_t projection;
  float CameraComponent::*value;
  float given;
};

/// EXPECTATION: one such value is enough for a Camera to be refused as it
/// is, and is the one that is brought to the nearest.
void check_each_camera_value() noexcept {
  for (const Unusable &unusable :
       {Unusable{kPerspective, &CameraComponent::fovRadians, 4.0F},
        Unusable{kOrthographic, &CameraComponent::orthographicSize, -1.0F},
        Unusable{kPerspective, &CameraComponent::nearPlane, -0.5F},
        Unusable{kPerspective, &CameraComponent::farPlane, 0.25F},
        Unusable{kPerspective, &CameraComponent::blendSpeed, -2.0F}}) {
    CameraComponent camera = own_camera();
    camera.projection = unusable.projection;
    g_tests.check(math::camera_is_valid(camera), "a Camera that works");
    camera.*unusable.value = unusable.given;
    const CameraComponent kept = math::nearest_valid_camera(camera);
    g_tests.check(!math::camera_is_valid(camera) &&
                      math::camera_is_valid(kept) &&
                      (kept.*unusable.value != unusable.given),
                  "one value is enough to keep a Camera from being shown");
  }
}

/// EXPECTATION: a Spring Arm's lag speed and collision radius are 0 or more;
/// its length may be negative, which holds the Camera before the pivot.
void check_arm() noexcept {
  SpringArmComponent arm{};
  arm.armLength = -3.0F;
  g_tests.check(math::spring_arm_is_valid(arm), "a negative length is one");
  arm.lagSpeed = -8.0F;
  arm.collisionRadius = -0.25F;
  const SpringArmComponent kept = math::nearest_valid_spring_arm(arm);
  g_tests.check(!math::spring_arm_is_valid(arm) &&
                    math::spring_arm_is_valid(kept) &&
                    (kept.lagSpeed == 0.0F) && (kept.collisionRadius == 0.0F) &&
                    (kept.armLength == arm.armLength),
                "a negative lag speed and radius become 0");
  for (float SpringArmComponent::*const value :
       {&SpringArmComponent::lagSpeed, &SpringArmComponent::collisionRadius}) {
    SpringArmComponent wrong{};
    wrong.*value = -1.0F;
    g_tests.check(!math::spring_arm_is_valid(wrong),
                  "either of them negative is refused as it is");
    wrong.*value = 0.0F;
    g_tests.check(math::spring_arm_is_valid(wrong), "and 0 is one");
  }
  for (float SpringArmComponent::*const value :
       {&SpringArmComponent::armLength, &SpringArmComponent::lagSpeed,
        &SpringArmComponent::collisionRadius}) {
    for (const float bad : {kNaN, kInfinity, -kInfinity}) {
      SpringArmComponent unusable{};
      unusable.*value = bad;
      g_tests.check(
          !math::spring_arm_is_valid(math::nearest_valid_spring_arm(unusable)),
          "a value that is not finite is refused");
    }
  }
  for (float math::Vec3::*const axis :
       {&math::Vec3::x, &math::Vec3::y, &math::Vec3::z}) {
    SpringArmComponent unusable{};
    unusable.offset.*axis = kNaN;
    g_tests.check(!math::spring_arm_is_valid(unusable),
                  "so is an offset that is not");
  }
}

} // namespace

int main() {
  check_nearest_of_each();
  check_unused_values();
  check_every_combination();
  check_refused();
  check_camera();
  check_each_camera_value();
  check_arm();
  return g_tests.finish("camera_lens");
}
