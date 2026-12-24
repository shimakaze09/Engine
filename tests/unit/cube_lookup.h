// Where a cube map is read along a direction, and whether a camera that
// draws one of its faces puts that direction there. Every pass that draws
// into a cube map has its cameras held to this one rule by its own suite.

#pragma once

#include "engine/math/mat4.h"
#include "engine/math/vec3.h"
#include "engine/math/vec4.h"

#include <array>
#include <cmath>
#include <cstddef>
#include <cstdio>
#include <initializer_list>

namespace engine::tests {

/// The place a lookup reads: the face, in the order of
/// renderer::CubeFace, and the share of its width and of its rows, counted
/// from the first row in memory.
struct CubeTexel final {
  std::size_t face = 0U;
  float column = 0.0F;
  float row = 0.0F;
};

/// The place read along `direction`: the Vulkan specification's table of
/// cube map faces, which the engine's own cube maps, uploaded with the same
/// rows on every device, already rely on.
inline CubeTexel cube_lookup(const math::Vec3 &direction) noexcept {
  const float x = std::fabs(direction.x);
  const float y = std::fabs(direction.y);
  const float z = std::fabs(direction.z);
  CubeTexel texel{};
  float across = 0.0F;
  float down = 0.0F;
  float major = 0.0F;
  if ((z >= x) && (z >= y)) {
    texel.face = (direction.z > 0.0F) ? 4U : 5U;
    across = (direction.z > 0.0F) ? direction.x : -direction.x;
    down = -direction.y;
    major = z;
  } else if (y >= x) {
    texel.face = (direction.y > 0.0F) ? 2U : 3U;
    across = direction.x;
    down = (direction.y > 0.0F) ? direction.z : -direction.z;
    major = y;
  } else {
    texel.face = (direction.x > 0.0F) ? 0U : 1U;
    across = (direction.x > 0.0F) ? -direction.z : direction.z;
    down = -direction.y;
    major = x;
  }
  texel.column = 0.5F * ((across / major) + 1.0F);
  texel.row = 0.5F * ((down / major) + 1.0F);
  return texel;
}

/// The directions that read face `face`: a five by five grid over it that
/// keeps off its edges and holds its middle, no two of them alike when the
/// face is mirrored either way or turned.
inline std::array<math::Vec3, 25> cube_face_directions(std::size_t face) {
  std::array<math::Vec3, 25> directions{};
  std::size_t next = 0U;
  for (const float down : {-0.9F, -0.4F, 0.0F, 0.3F, 0.8F}) {
    for (const float across : {-0.85F, -0.35F, 0.0F, 0.45F, 0.95F}) {
      const std::array<math::Vec3, 6> onFace = {
          {math::Vec3(1.0F, -down, -across), math::Vec3(-1.0F, -down, across),
           math::Vec3(across, 1.0F, down), math::Vec3(across, -1.0F, -down),
           math::Vec3(across, -down, 1.0F), math::Vec3(-across, -down, -1.0F)}};
      directions[next] = onFace[face];
      ++next;
    }
  }
  return directions;
}

/// Whether the camera `viewProjection`, standing at `eye`, draws face
/// `face` the way it is read: everything `distance` times one of the face's
/// directions away lands in the row and column a lookup along the direction
/// takes. `bottomLeft` says that the first row in memory is the bottom of a
/// drawn picture rather than its top. Prints the first direction that lands
/// elsewhere.
inline bool draws_face_as_read(const math::Mat4 &viewProjection,
                               const math::Vec3 &eye, std::size_t face,
                               float distance, bool bottomLeft) noexcept {
  // A hundredth of a texel of the largest face drawn, 1024 across: room for
  // the rounding of a position metres from the origin, and for nothing a
  // picture could show.
  constexpr float kTolerance = 0.01F / 1024.0F;
  for (const math::Vec3 &direction : cube_face_directions(face)) {
    const math::Vec3 point = math::add(eye, math::mul(direction, distance));
    const math::Vec4 clip =
        math::mul(viewProjection, math::Vec4(point.x, point.y, point.z, 1.0F));
    const CubeTexel texel = cube_lookup(direction);
    const float up = clip.y / clip.w;
    const float column = 0.5F * ((clip.x / clip.w) + 1.0F);
    const float row = 0.5F * (bottomLeft ? (1.0F + up) : (1.0F - up));
    if ((texel.face != face) || !(clip.w > 0.0F) ||
        (std::fabs(column - texel.column) > kTolerance) ||
        (std::fabs(row - texel.row) > kTolerance)) {
      std::fprintf(
          stderr,
          "face %zu draws (%.2f, %.2f, %.2f) at column %.4f row "
          "%.4f; it is read from face %zu at %.4f, %.4f\n",
          face, static_cast<double>(direction.x),
          static_cast<double>(direction.y), static_cast<double>(direction.z),
          static_cast<double>(column), static_cast<double>(row), texel.face,
          static_cast<double>(texel.column), static_cast<double>(texel.row));
      return false;
    }
  }
  return true;
}

} // namespace engine::tests
