// Says what a picture of the scene can be taken with: the projection, angle,
// size and planes that a Camera, a camera manager's entry and a Scene Capture
// each hold, the one test of them, and the nearest that passes it.

#pragma once

#include <algorithm>
#include <cmath>
#include <cstdint>

#include "engine/math/scalar.h"

namespace engine::math {

/// Perspective vs orthographic projection selection for CameraComponent.
/// Stored as a plain uint32 (not a scoped enum) so the field stays in the
/// component's fully-generic reflected codec/editor path alongside its
/// other numeric fields; this alias exists only for readable C++ compares.
enum class CameraProjection : std::uint32_t {
  Perspective = 0U,
  Orthographic = 1U
};

/// Number of CameraProjection values; a stored projection at or past it is
/// one this build does not know, and every ingress refuses it.
inline constexpr std::uint32_t kCameraProjectionCount = 2U;

/// True when `projection` names a CameraProjection this build knows.
[[nodiscard]] constexpr bool
camera_projection_known(std::uint32_t projection) noexcept {
  return projection < kCameraProjectionCount;
}

/// The one test for an orthographic projection, shared by the camera
/// manager, the renderer and the scripting bridge so they cannot disagree.
[[nodiscard]] constexpr bool
projection_is_orthographic(std::uint32_t projection) noexcept {
  return projection ==
         static_cast<std::uint32_t>(CameraProjection::Orthographic);
}

/// The narrowest and the widest a perspective view is authored to open, in
/// degrees, and what one that no projection exists for is brought to.
inline constexpr float kNarrowestViewDegrees = 1.0F;
inline constexpr float kWidestViewDegrees = 179.0F;
/// The nearest to the eye a near plane is authored, in world units, and the
/// least room a near plane that has passed its far plane is left.
inline constexpr float kNearestPlane = 0.001F;
/// The smallest half-height an orthographic view is authored with.
inline constexpr float kSmallestViewSize = 0.01F;

/// What one view is taken with. Lengths are in world units.
struct CameraLens final {
  std::uint32_t projection = 0U;    ///< A CameraProjection.
  float fovRadians = 1.0471975512F; ///< Vertical; only a Perspective uses it.
  float orthographicSize = 5.0F;    ///< Half-height; only Orthographic.
  float nearPlane = 0.1F;
  float farPlane = 100.0F;
};

namespace detail {

/// The angles between which a perspective projection exists: at none it
/// would be infinitely narrow, and past a half turn it turns the picture
/// over.
inline constexpr float kLeastFieldOfView = 1.0e-4F;
inline constexpr float kFieldOfViewEnd = kDetPi;

/// True when no value of `lens` is infinite or not a number, those its
/// projection does not use included.
[[nodiscard]] inline bool lens_is_finite(const CameraLens &lens) noexcept {
  return std::isfinite(lens.fovRadians) &&
         std::isfinite(lens.orthographicSize) &&
         std::isfinite(lens.nearPlane) && std::isfinite(lens.farPlane);
}

} // namespace detail

/// True when a picture can be taken with `lens`: a projection this build
/// knows, finite values, the near plane in front of the eye and the far one
/// beyond it, and the angle or the size, whichever the projection uses, one
/// that a projection exists for.
[[nodiscard]] inline bool
camera_lens_is_valid(const CameraLens &lens) noexcept {
  if (!camera_projection_known(lens.projection) ||
      !detail::lens_is_finite(lens) || !(lens.nearPlane > 0.0F) ||
      !(lens.farPlane > lens.nearPlane)) {
    return false;
  }
  return projection_is_orthographic(lens.projection)
             ? (lens.orthographicSize > 0.0F)
             : ((lens.fovRadians >= detail::kLeastFieldOfView) &&
                (lens.fovRadians < detail::kFieldOfViewEnd));
}

/// `lens` with what no picture can be taken with brought to the nearest that
/// one can, and all else as it is. The far plane gives way to the near one,
/// whichever of them was changed, as in Cinemachine's LensSettings. A value
/// that is not finite has no nearest, nor has a projection this build does
/// not know: they stay for camera_lens_is_valid to refuse.
[[nodiscard]] inline CameraLens nearest_valid_lens(CameraLens lens) noexcept {
  constexpr float kRadiansPerDegree = kDetPi / 180.0F;
  // A plane far from the eye leaves room by its distance: a float resolves
  // no millimetre there.
  constexpr float kLeastDepthShare = 0.001F;
  if (!detail::lens_is_finite(lens)) {
    return lens;
  }
  if (projection_is_orthographic(lens.projection)) {
    if (!(lens.orthographicSize > 0.0F)) {
      lens.orthographicSize = kSmallestViewSize;
    }
  } else if (lens.fovRadians < detail::kLeastFieldOfView) {
    lens.fovRadians = kNarrowestViewDegrees * kRadiansPerDegree;
  } else if (!(lens.fovRadians < detail::kFieldOfViewEnd)) {
    lens.fovRadians = kWidestViewDegrees * kRadiansPerDegree;
  }
  if (!(lens.nearPlane > 0.0F)) {
    lens.nearPlane = kNearestPlane;
  }
  if (!(lens.farPlane > lens.nearPlane)) {
    lens.farPlane = lens.nearPlane +
                    std::max(kNearestPlane, lens.nearPlane * kLeastDepthShare);
  }
  return lens;
}

} // namespace engine::math
