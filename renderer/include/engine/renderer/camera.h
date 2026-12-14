// Declares camera types and APIs for the Engine renderer system.

#pragma once

#include <cstdint>

#include "engine/math/mat4.h"
#include "engine/math/vec3.h"
#include "engine/math/world_component_types.h"

namespace engine::renderer {

/// Position/target/up plus projection parameters for a camera.
struct CameraState final {
  /// Projection kinds, the math layer's CameraProjection values; whether
  /// one is orthographic is math::projection_is_orthographic's to say.
  static constexpr std::uint32_t kProjectionPerspective =
      static_cast<std::uint32_t>(math::CameraProjection::Perspective);
  static constexpr std::uint32_t kProjectionOrthographic =
      static_cast<std::uint32_t>(math::CameraProjection::Orthographic);

  math::Vec3 position = math::Vec3(0.0F, 2.0F, 5.0F);
  math::Vec3 target   = math::Vec3(0.0F, 0.0F, 0.0F);
  math::Vec3 up       = math::Vec3(0.0F, 1.0F, 0.0F);
  float fovRadians    = 1.0471975512F; // 60 degrees; used when Perspective
  float nearPlane     = 0.1F;
  float farPlane      = 100.0F;
  std::uint32_t projection = kProjectionPerspective;
  float orthographicSize = 5.0F; ///< Half-height, world units; Orthographic.
  /// The render layers the camera draws (math::CameraComponent's
  /// cullingMask); render prep leaves out a mesh on none of them.
  std::uint32_t cullingMask = math::kRenderLayersAll;
  /// The render layers drawn over the finished image (math::CameraComponent's
  /// overlayMask).
  std::uint32_t overlayMask = 0U;
};

/// A camera's near and far planes after the projection's fallbacks: what
/// the projection actually clips to.
struct CameraDepthRange final {
  float nearPlane = 0.1F;
  float farPlane = 100.0F;
};

/// The depth range camera_projection_matrix builds with: a near plane that
/// is not positive falls back to 0.1, a far plane not beyond the near one
/// to 100. Anything that measures depth against the camera's range reads
/// it here, so it can never disagree with the projection.
CameraDepthRange camera_depth_range(const CameraState &camera) noexcept;

// Builds the camera's projection matrix for the given aspect with the
// flush path's sanitization (fov/near/far/ortho-size fallbacks). Every
// consumer of the active camera's projection — the GL flush, render-prep
// CPU culling, scene captures, the editor's frustum gizmo — must build
// through this one helper so they can never disagree.
math::Mat4 camera_projection_matrix(const CameraState &camera,
                                    float aspect) noexcept;

/// `previous` moved toward `current` by `alpha` (0 is previous, 1 is
/// current), as a frame between two fixed-step camera samples shows them:
/// position, target, up (renormalized) and field of view blend linearly;
/// the orthographic half-height blends only when both samples have the
/// same projection kind, since no matrix lies between a perspective and
/// an orthographic one; the projection kind and clip planes are the
/// current sample's. Cannot fail; allocates nothing.
CameraState blend_camera_states(const CameraState &previous,
                                const CameraState &current,
                                float alpha) noexcept;

/// Sets the requested value for active camera.
void       set_active_camera(const CameraState &camera) noexcept;
/// The camera state the renderer will use this frame.
CameraState get_active_camera() noexcept;

} // namespace engine::renderer
