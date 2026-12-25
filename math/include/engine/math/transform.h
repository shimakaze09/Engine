// TRS composition/decomposition, the blend between two model matrices and
// camera/projection matrix builders, defined inline; compose_trs runs per
// entity per frame.

#pragma once

#include <cassert>
#include <cmath>
#include <cstddef>

#include "engine/math/mat4.h"
#include "engine/math/quat.h"
#include "engine/math/vec3.h"

namespace engine::math {

/// Builds a column-major model matrix applying scale, then rotation, then
/// translation.
inline Mat4 compose_trs(const Vec3 &translation, const Quat &rotation,
                        const Vec3 &scale) noexcept {
  Mat4 result = to_mat4(rotation);
  result.columns[0] = mul(result.columns[0], scale.x);
  result.columns[1] = mul(result.columns[1], scale.y);
  result.columns[2] = mul(result.columns[2], scale.z);
  result.columns[3] = Vec4(translation.x, translation.y, translation.z, 1.0F);
  return result;
}

/// How many times larger a matrix's basis makes a volume: the determinant of
/// its upper 3x3, negative for a basis that turns a shape into its mirror
/// image and zero for one that flattens it.
inline float basis_determinant(const Mat4 &value) noexcept {
  const Vec4 &c0 = value.columns[0];
  const Vec4 &c1 = value.columns[1];
  const Vec4 &c2 = value.columns[2];
  return c0.x * (c1.y * c2.z - c1.z * c2.y) -
         c1.x * (c0.y * c2.z - c0.z * c2.y) +
         c2.x * (c0.y * c1.z - c0.z * c1.y);
}

/// Whether a model matrix draws its mesh as its mirror image, which a
/// negative scale on one axis or on all three does, its own or a parent's.
/// The mesh's triangles then wind the other way round on screen.
inline bool mirrors(const Mat4 &model) noexcept {
  return basis_determinant(model) < 0.0F;
}

/// `direction`, of a beam or a view that belongs to an object, as the object's
/// matrix turns its mesh: mirrored and stretched with it. Where the matrix
/// flattens it to nothing, as on an object scaled to zero, as `rotation`, the
/// object's world rotation, turns it. Not normalized.
inline Vec3 turned_direction(const Mat4 &model, const Quat &rotation,
                             const Vec3 &direction) noexcept {
  // Far below the scale of anything that shows.
  constexpr float kFlattened = 1.0e-6F;
  const Vec3 turned = transform_vector(model, direction);
  return (length(turned) > kFlattened) ? turned
                                       : rotate_vector(direction, rotation);
}

/// The rotation that turns a thing already mirrored as `rotation` turns it
/// before the mirror, which is the negative axes of `scale`. A turn about one
/// axis carries the other two into each other, so it goes the other way where
/// just one of those is mirrored. `rotation` to the bit where no axis is
/// mirrored, or all three are.
constexpr Quat mirrored_rotation(const Vec3 &scale,
                                 const Quat &rotation) noexcept {
  const float x = (scale.x < 0.0F) ? -1.0F : 1.0F;
  const float y = (scale.y < 0.0F) ? -1.0F : 1.0F;
  const float z = (scale.z < 0.0F) ? -1.0F : 1.0F;
  return Quat(y * z * rotation.x, x * z * rotation.y, x * y * rotation.z,
              rotation.w);
}

/// The world rotation of a child turned by `local` below a parent of this
/// world rotation and scale. With the product of the scales, axis by axis, it
/// makes up the child's matrix, mirrored or not, except where a parent
/// stretched along one axis shears what is turned against it.
inline Quat child_rotation(const Quat &parentRotation, const Vec3 &parentScale,
                           const Quat &local) noexcept {
  return normalize(mul(parentRotation, mirrored_rotation(parentScale, local)));
}

/// The local rotation whose child_rotation below that parent is `world`.
inline Quat local_rotation(const Quat &parentRotation, const Vec3 &parentScale,
                           const Quat &world) noexcept {
  return normalize(
      mirrored_rotation(parentScale, relative(parentRotation, world)));
}

/// The rotation that points -Z and +Y where they point on the mesh of an
/// object with this world rotation and scale. It is what a view goes by, which
/// has a way ahead and a way up but no mirror image of its own: a mirror along
/// either axis turns that one round, and one along X changes nothing.
constexpr Quat facing_rotation(const Quat &rotation,
                               const Vec3 &scale) noexcept {
  const bool over = scale.y < 0.0F;
  const bool about = scale.z < 0.0F;
  if (!over && !about) {
    return rotation;
  }
  // Half a turn about the axis that leaves the right one of the two alone.
  const Quat half = (over && about) ? Quat(1.0F, 0.0F, 0.0F, 0.0F)
                    : about         ? Quat(0.0F, 1.0F, 0.0F, 0.0F)
                                    : Quat(0.0F, 0.0F, 1.0F, 0.0F);
  return mul(rotation, half);
}

/// Largest |cosine| allowed between two basis axes of a matrix taken as
/// TRS, and largest change of one between two matrices taken to shear alike:
/// 1e-3 is about 0.06 degrees off square, far above the float round-off of
/// composing, inverting and multiplying TRS matrices, and far below the
/// shear a non-uniformly scaled parent puts on a rotated child.
inline constexpr float kTrsShearTolerance = 1.0e-3F;

/// The cosines of the angles between a matrix's basis axes: x to y, x to z
/// and y to z. All zero for a basis that does not shear, and unchanged by
/// turning or sizing the whole; an axis of no length gives zeros.
inline Vec3 axis_cosines(const Mat4 &value) noexcept {
  Vec3 axes[3];
  for (std::size_t i = 0U; i < 3U; ++i) {
    const Vec4 &column = value.columns[i];
    const Vec3 axis(column.x, column.y, column.z);
    axes[i] = div(axis, length(axis));
  }
  return Vec3(dot(axes[0], axes[1]), dot(axes[0], axes[2]),
              dot(axes[1], axes[2]));
}

/// Whether two bases shear alike, by their axis_cosines.
inline bool same_shear(const Vec3 &lhs, const Vec3 &rhs) noexcept {
  const Vec3 change = sub(lhs, rhs);
  return (std::fabs(change.x) <= kTrsShearTolerance) &&
         (std::fabs(change.y) <= kTrsShearTolerance) &&
         (std::fabs(change.z) <= kTrsShearTolerance);
}

/// Smallest basis length taken as a scale; below it the matrix is
/// singular for TRS purposes.
inline constexpr float kTrsMinScale = 1.0e-8F;

/// Splits a matrix into translation, rotation and scale. Returns false,
/// leaving the outputs unset, for a matrix that is not TRS: a non-finite
/// value, a basis axis shorter than kTrsMinScale (singular), or two axes
/// further from perpendicular than kTrsShearTolerance (sheared, as a
/// rotated child of a non-uniformly scaled parent is), since any rotation
/// taken from such a basis is not a rotation. The rotation returned is
/// unit length. A mirrored basis (negative determinant) is accepted and
/// folded into a negative scale.z; a caller that cannot hold a mirror
/// (the skeleton importer) refuses a negative scale.z itself.
inline bool decompose_trs(const Mat4 &value, Vec3 *outTranslation,
                          Quat *outRotation, Vec3 *outScale) noexcept {
  if ((outTranslation == nullptr) || (outRotation == nullptr) ||
      (outScale == nullptr)) {
    return false;
  }

  const Vec3 translation(value.columns[3].x, value.columns[3].y,
                         value.columns[3].z);
  if (!std::isfinite(translation.x) || !std::isfinite(translation.y) ||
      !std::isfinite(translation.z)) {
    return false;
  }
  Vec3 scale(
      length(Vec3(value.columns[0].x, value.columns[0].y, value.columns[0].z)),
      length(Vec3(value.columns[1].x, value.columns[1].y, value.columns[1].z)),
      length(Vec3(value.columns[2].x, value.columns[2].y, value.columns[2].z)));
  // Written so a NaN or infinite length fails too.
  if (!(scale.x > kTrsMinScale) || !(scale.y > kTrsMinScale) ||
      !(scale.z > kTrsMinScale) || !std::isfinite(scale.x) ||
      !std::isfinite(scale.y) || !std::isfinite(scale.z)) {
    return false;
  }

  Mat4 rotationOnly = value;
  rotationOnly.columns[3] = Vec4(0.0F, 0.0F, 0.0F, 1.0F);
  for (std::size_t column = 0U; column < 3U; ++column) {
    const float axisScale = (column == 0U)   ? scale.x
                            : (column == 1U) ? scale.y
                                             : scale.z;
    rotationOnly.columns[column].x /= axisScale;
    rotationOnly.columns[column].y /= axisScale;
    rotationOnly.columns[column].z /= axisScale;
  }

  if (!same_shear(axis_cosines(rotationOnly), Vec3())) {
    return false;
  }

  if (basis_determinant(rotationOnly) < 0.0F) {
    Vec4 &c2 = rotationOnly.columns[2];
    scale.z = -scale.z;
    c2.x = -c2.x;
    c2.y = -c2.y;
    c2.z = -c2.z;
  }

  *outTranslation = translation;
  *outScale = scale;
  *outRotation = normalize(from_mat4(rotationOnly));
  return true;
}

/// The rotation of a matrix's basis with scale and shear removed: the X
/// axis kept, Y made perpendicular to it, Z completing a right-handed
/// frame (Gram-Schmidt). Unlike decompose_trs it accepts a sheared basis,
/// for comparing two poses of one sheared matrix; false for a singular
/// one.
inline bool basis_rotation(const Mat4 &value, Quat *outRotation) noexcept {
  if (outRotation == nullptr) {
    return false;
  }
  const Vec3 x(value.columns[0].x, value.columns[0].y, value.columns[0].z);
  const Vec3 y(value.columns[1].x, value.columns[1].y, value.columns[1].z);
  const float lengthX = length(x);
  if (!(lengthX > kTrsMinScale) || !std::isfinite(lengthX)) {
    return false;
  }
  const Vec3 axisX = div(x, lengthX);
  const Vec3 rejected = sub(y, mul(axisX, dot(y, axisX)));
  const float lengthY = length(rejected);
  if (!(lengthY > kTrsMinScale) || !std::isfinite(lengthY)) {
    return false;
  }
  const Vec3 axisY = div(rejected, lengthY);
  const Vec3 axisZ = cross(axisX, axisY);
  const Mat4 frame(Vec4(axisX.x, axisX.y, axisX.z, 0.0F),
                   Vec4(axisY.x, axisY.y, axisY.z, 0.0F),
                   Vec4(axisZ.x, axisZ.y, axisZ.z, 0.0F),
                   Vec4(0.0F, 0.0F, 0.0F, 1.0F));
  *outRotation = normalize(from_mat4(frame));
  return true;
}

/// Whether two matrices have the same basis, to the bit but for the sign of
/// a zero.
inline bool same_basis(const Mat4 &lhs, const Mat4 &rhs) noexcept {
  bool same = true;
  for (std::size_t axis = 0U; axis < 3U; ++axis) {
    const Vec4 &a = lhs.columns[axis];
    const Vec4 &b = rhs.columns[axis];
    same = same && (a.x == b.x) && (a.y == b.y) && (a.z == b.z) && (a.w == b.w);
  }
  return same;
}

/// The rotation from the way `from` turns an object to the way `to` turns it,
/// its model matrices a moment apart. None where both have the same basis, or
/// where one is flattened and has no rotation.
inline Quat turn_between(const Mat4 &from, const Mat4 &to) noexcept {
  Quat turnFrom{};
  Quat turnTo{};
  if (same_basis(from, to) || !basis_rotation(from, &turnFrom) ||
      !basis_rotation(to, &turnTo)) {
    return Quat();
  }
  return normalize(mul(turnTo, conjugate(turnFrom)));
}

/// An object's model matrix `alpha`, 0 to 1, of the way from `from` to `to`,
/// its matrices a moment apart: `from` and `to` themselves at the ends, to
/// within float rounding, whatever a stretched or mirrored parent made of
/// them. The place blends linearly, and a basis both share is kept to the
/// bit. Where the basis turns as a whole, sheared or not, it goes along the
/// arc between the two rotations and its scale blends linearly, so what turns
/// keeps its shape. Where the shear changes, as for a child that turns under
/// a stretched parent, the axes blend linearly, which for a turn of h radians
/// is off by h * h / 8 of their length at most. Between a shape and its
/// mirror image lies a flat one, so there the basis is `to`'s all along.
/// Affine matrices only.
inline Mat4 interpolate_transform(const Mat4 &from, const Mat4 &to,
                                  float alpha) noexcept {
  Mat4 result = to;
  result.columns[3] = lerp(from.columns[3], to.columns[3], alpha);
  if (same_basis(from, to) ||
      ((basis_determinant(from) * basis_determinant(to)) < 0.0F)) {
    return result;
  }
  // The rotations to take out before the axes blend: none unless both ends
  // shear alike, and none from a flattened basis, which has no rotation.
  Quat turnFrom{};
  Quat turnTo{};
  if (!same_shear(axis_cosines(from), axis_cosines(to)) ||
      !basis_rotation(from, &turnFrom) || !basis_rotation(to, &turnTo)) {
    turnFrom = Quat();
    turnTo = Quat();
  }
  const Mat4 unturnFrom = transpose(to_mat4(turnFrom));
  const Mat4 unturnTo = transpose(to_mat4(turnTo));
  const Mat4 turn = to_mat4(slerp(turnFrom, turnTo, alpha));
  for (std::size_t axis = 0U; axis < 3U; ++axis) {
    result.columns[axis] =
        mul(turn, lerp(mul(unturnFrom, from.columns[axis]),
                       mul(unturnTo, to.columns[axis]), alpha));
  }
  return result;
}

/// Right-handed view matrix looking from eye toward target.
inline Mat4 look_at(const Vec3 &eye, const Vec3 &target,
                    const Vec3 &up) noexcept {
  const Vec3 forward = normalize(sub(target, eye));
  const Vec3 right = normalize(cross(forward, up));
  const Vec3 trueUp = cross(right, forward);

  return Mat4(
      Vec4(right.x, trueUp.x, -forward.x, 0.0F),
      Vec4(right.y, trueUp.y, -forward.y, 0.0F),
      Vec4(right.z, trueUp.z, -forward.z, 0.0F),
      Vec4(-dot(right, eye), -dot(trueUp, eye), dot(forward, eye), 1.0F));
}

/// Right-handed perspective projection with OpenGL clip depth [-1, 1].
inline Mat4 perspective(float verticalFovRadians, float aspect, float nearZ,
                        float farZ) noexcept {
#ifndef NDEBUG
  assert(aspect > 0.0F);
  assert(nearZ > 0.0F);
  assert(farZ > nearZ);
  assert(std::fabs(verticalFovRadians) > 1.0e-6F);
#endif

  const float halfFov = 0.5F * verticalFovRadians;
  const float invTan = 1.0F / std::tan(halfFov);
  const float invDepth = 1.0F / (nearZ - farZ);

  return Mat4(Vec4(invTan / aspect, 0.0F, 0.0F, 0.0F),
              Vec4(0.0F, invTan, 0.0F, 0.0F),
              Vec4(0.0F, 0.0F, (farZ + nearZ) * invDepth, -1.0F),
              Vec4(0.0F, 0.0F, (2.0F * farZ * nearZ) * invDepth, 0.0F));
}

/// Right-handed perspective projection with clip depth [0, 1]
/// (Vulkan/Metal/D3D convention; the bgfx backend selects it through
/// DeviceCaps::depthZeroToOne when the live API is not GL-family).
inline Mat4 perspective_zero_one(float verticalFovRadians, float aspect,
                                 float nearZ, float farZ) noexcept {
#ifndef NDEBUG
  assert(aspect > 0.0F);
  assert(nearZ > 0.0F);
  assert(farZ > nearZ);
  assert(std::fabs(verticalFovRadians) > 1.0e-6F);
#endif

  const float halfFov = 0.5F * verticalFovRadians;
  const float invTan = 1.0F / std::tan(halfFov);
  const float invDepth = 1.0F / (nearZ - farZ);

  return Mat4(Vec4(invTan / aspect, 0.0F, 0.0F, 0.0F),
              Vec4(0.0F, invTan, 0.0F, 0.0F),
              Vec4(0.0F, 0.0F, farZ * invDepth, -1.0F),
              Vec4(0.0F, 0.0F, (farZ * nearZ) * invDepth, 0.0F));
}

/// Right-handed orthographic projection with OpenGL clip depth [-1, 1].
inline Mat4 ortho(float left, float right, float bottom, float top,
                  float nearZ, float farZ) noexcept {
#ifndef NDEBUG
  assert(right > left);
  assert(top > bottom);
  assert(farZ > nearZ);
#endif

  const float invWidth = 1.0F / (right - left);
  const float invHeight = 1.0F / (top - bottom);
  const float invDepth = 1.0F / (farZ - nearZ);

  return Mat4(Vec4(2.0F * invWidth, 0.0F, 0.0F, 0.0F),
              Vec4(0.0F, 2.0F * invHeight, 0.0F, 0.0F),
              Vec4(0.0F, 0.0F, -2.0F * invDepth, 0.0F),
              Vec4(-(right + left) * invWidth, -(top + bottom) * invHeight,
                   -(farZ + nearZ) * invDepth, 1.0F));
}

/// Right-handed orthographic projection with clip depth [0, 1]
/// (Vulkan/Metal/D3D convention; see perspective_zero_one).
inline Mat4 ortho_zero_one(float left, float right, float bottom, float top,
                           float nearZ, float farZ) noexcept {
#ifndef NDEBUG
  assert(right > left);
  assert(top > bottom);
  assert(farZ > nearZ);
#endif

  const float invWidth = 1.0F / (right - left);
  const float invHeight = 1.0F / (top - bottom);
  const float invDepth = 1.0F / (farZ - nearZ);

  return Mat4(Vec4(2.0F * invWidth, 0.0F, 0.0F, 0.0F),
              Vec4(0.0F, 2.0F * invHeight, 0.0F, 0.0F),
              Vec4(0.0F, 0.0F, -invDepth, 0.0F),
              Vec4(-(right + left) * invWidth, -(top + bottom) * invHeight,
                   -nearZ * invDepth, 1.0F));
}

} // namespace engine::math
