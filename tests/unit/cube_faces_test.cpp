// Verifies the cube map faces the engine draws (cube_faces.h) on each kind
// of device: one that keeps a drawn picture's bottom row first and one that
// keeps its top row first, each with both ranges of clip depth. Every
// direction of every face lands on the texel a lookup along it reads
// (#1670: on a device of the second kind each face was upside down), depth
// runs from the near plane to the far one, and the cull mode that goes with
// the projection drops the triangles turned away from the camera, not the
// ones facing it.

#include "cube_faces.h"
#include "cube_lookup.h"

#include "../fake_render_device.h"
#include "../test_harness.h"

#include "engine/math/mat4.h"
#include "engine/math/vec3.h"
#include "engine/math/vec4.h"
#include "engine/renderer/render_device.h"

#include <array>
#include <cmath>
#include <cstddef>
#include <initializer_list>
#include <utility>

namespace {

using engine::math::Mat4;
using engine::math::Vec3;
using engine::math::Vec4;
using engine::renderer::CullMode;
using engine::renderer::kCubeFaceCount;

constexpr float kNear = 0.25F;
constexpr float kFar = 40.0F;
constexpr Vec3 kEye(3.0F, -2.0F, 5.0F);

/// Makes the fake device keep its pictures and depths the given way.
void use_device(bool bottomLeft, bool depthZeroOne) noexcept {
  engine::tests::reset_fake_device();
  engine::renderer::DeviceCaps &caps = engine::tests::fake_device().caps;
  caps.textureOriginBottomLeft = bottomLeft;
  caps.depthZeroToOne = depthZeroOne;
}

Mat4 face_camera(std::size_t face) noexcept {
  return engine::math::mul(engine::renderer::cube_face_projection(kNear, kFar),
                           engine::renderer::cube_face_view(kEye, face));
}

Vec4 clip_of(const Mat4 &camera, const Vec3 &point) noexcept {
  return engine::math::mul(camera, Vec4(point.x, point.y, point.z, 1.0F));
}

/// EXPECTATION: near and far, what lies along a direction is drawn where a
/// lookup along it reads.
void test_faces_are_drawn_as_read(engine::tests::TestContext &t,
                                  bool bottomLeft) noexcept {
  for (std::size_t face = 0U; face < kCubeFaceCount; ++face) {
    for (const float distance : {0.5F, 7.0F, 35.0F}) {
      t.check(engine::tests::draws_face_as_read(face_camera(face), kEye, face,
                                                distance, bottomLeft),
              "a face draws each direction where it is read");
    }
  }
}

/// EXPECTATION: a face's depth is the device's lowest at the near plane, 1
/// at the far one and in between inside.
void test_depth_spans_the_planes(engine::tests::TestContext &t,
                                 bool depthZeroOne) noexcept {
  const float lowest = depthZeroOne ? 0.0F : -1.0F;
  for (std::size_t face = 0U; face < kCubeFaceCount; ++face) {
    // The middle of the face's grid is the way its camera looks.
    const Vec3 ahead = engine::tests::cube_face_directions(face)[12];
    const auto depth_at = [&](float distance) {
      const Vec4 clip =
          clip_of(face_camera(face),
                  engine::math::add(kEye, engine::math::mul(ahead, distance)));
      return clip.z / clip.w;
    };
    t.check(std::fabs(depth_at(kNear) - lowest) < 1.0e-4F,
            "the near plane is the lowest depth");
    t.check(std::fabs(depth_at(kFar) - 1.0F) < 1.0e-4F,
            "the far plane is depth 1");
    t.check((depth_at(1.0F) > lowest) && (depth_at(1.0F) < depth_at(2.0F)) &&
                (depth_at(2.0F) < 1.0F),
            "depth grows with the distance");
  }
}

/// Whether a triangle with its front to the camera in the middle of face
/// `face`, or with its back when `turned`, is drawn under `cull`. A
/// triangle's front is the side it winds counter-clockwise on in the
/// picture, the way up normalized device coordinates have it.
bool drawn(std::size_t face, bool turned, CullMode cull) noexcept {
  const std::array<Vec3, 25> onFace = engine::tests::cube_face_directions(face);
  const Mat4 camera = face_camera(face);
  // Three points around the middle, then ordered so that the normal of the
  // front, (b - a) x (c - a), points back at the camera or away from it.
  std::array<Vec3, 3> corners = {onFace[6], onFace[8], onFace[17]};
  const Vec3 normal =
      engine::math::cross(engine::math::sub(corners[1], corners[0]),
                          engine::math::sub(corners[2], corners[0]));
  const bool facesCamera = engine::math::dot(normal, onFace[12]) < 0.0F;
  if (facesCamera == turned) {
    std::swap(corners[1], corners[2]);
  }
  std::array<Vec4, 3> clip{};
  for (std::size_t i = 0U; i < corners.size(); ++i) {
    clip[i] = clip_of(camera, engine::math::add(kEye, corners[i]));
  }
  const auto along = [&clip](std::size_t to, bool vertical) {
    const Vec4 &from = clip[0];
    return vertical ? ((clip[to].y / clip[to].w) - (from.y / from.w))
                    : ((clip[to].x / clip[to].w) - (from.x / from.w));
  };
  const float area = (along(1U, false) * along(2U, true)) -
                     (along(2U, false) * along(1U, true));
  const bool front = area > 0.0F;
  return (cull == CullMode::None) || ((cull == CullMode::Back) == front);
}

/// EXPECTATION: under the shared cull mode a triangle facing the camera is
/// drawn and one facing away is not.
void test_back_faces_are_dropped(engine::tests::TestContext &t) noexcept {
  const CullMode cull = engine::renderer::cube_face_back_cull();
  for (std::size_t face = 0U; face < kCubeFaceCount; ++face) {
    t.check(drawn(face, false, cull), "a front towards the camera is drawn");
    t.check(!drawn(face, true, cull), "a back towards the camera is dropped");
  }
}

} // namespace

int main() {
  engine::tests::TestContext t{};
  for (const bool bottomLeft : {true, false}) {
    for (const bool depthZeroOne : {true, false}) {
      use_device(bottomLeft, depthZeroOne);
      test_faces_are_drawn_as_read(t, bottomLeft);
      test_depth_spans_the_planes(t, depthZeroOne);
      test_back_faces_are_dropped(t);
    }
  }
  return t.finish("cube_faces_test");
}
