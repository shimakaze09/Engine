// Implements the shared view, projection and culling of the cube map faces
// the engine draws.

#include "cube_faces.h"

#include <array>

#include "engine/math/transform.h"
#include "engine/renderer/device_conventions.h"

namespace engine::renderer {

namespace {

/// Where one face's camera looks and which way its picture is up.
struct FaceAxes final {
  math::Vec3 forward;
  math::Vec3 up;
};

/// +X, -X, +Y, -Y, +Z, -Z. The up vectors are the ones that put a face's
/// first row where lookups look for it when that row is the picture's bottom
/// one: up for the faces around the horizon is the world's down.
constexpr std::array<FaceAxes, kCubeFaceCount> kFaces = {{
    {math::Vec3(1.0F, 0.0F, 0.0F), math::Vec3(0.0F, -1.0F, 0.0F)},
    {math::Vec3(-1.0F, 0.0F, 0.0F), math::Vec3(0.0F, -1.0F, 0.0F)},
    {math::Vec3(0.0F, 1.0F, 0.0F), math::Vec3(0.0F, 0.0F, 1.0F)},
    {math::Vec3(0.0F, -1.0F, 0.0F), math::Vec3(0.0F, 0.0F, -1.0F)},
    {math::Vec3(0.0F, 0.0F, 1.0F), math::Vec3(0.0F, -1.0F, 0.0F)},
    {math::Vec3(0.0F, 0.0F, -1.0F), math::Vec3(0.0F, -1.0F, 0.0F)},
}};

constexpr float kQuarterTurn = 1.57079632679F;

} // namespace

math::Mat4 cube_face_view(const math::Vec3 &position,
                          std::size_t face) noexcept {
  const FaceAxes &axes = kFaces[face];
  return math::look_at(position, math::add(position, axes.forward), axes.up);
}

math::Mat4 cube_face_projection(float nearPlane, float farPlane) noexcept {
  math::Mat4 projection =
      device_depth_zero_one()
          ? math::perspective_zero_one(kQuarterTurn, 1.0F, nearPlane, farPlane)
          : math::perspective(kQuarterTurn, 1.0F, nearPlane, farPlane);
  if (!device_target_origin_bottom_left()) {
    projection.columns[1].y = -projection.columns[1].y;
  }
  return projection;
}

CullMode cube_face_back_cull() noexcept {
  return device_target_origin_bottom_left() ? CullMode::Back : CullMode::Front;
}

} // namespace engine::renderer
