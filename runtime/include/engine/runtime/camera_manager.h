// Declares camera manager types and APIs for the Engine runtime world.

#pragma once

#include <cstddef>
#include <cstdint>

#include "engine/core/entity.h"
#include "engine/math/vec3.h"
#include "engine/math/world_component_types.h"

namespace engine::runtime {

/// A single camera on the priority stack.
struct CameraEntry final {
  math::Vec3 position = math::Vec3(0.0F, 2.0F, 5.0F);
  math::Vec3 target = math::Vec3(0.0F, 0.0F, 0.0F);
  math::Vec3 up = math::Vec3(0.0F, 1.0F, 0.0F);
  float fovRadians = 1.0471975512F; // 60 degrees; used when Perspective
  float nearPlane = 0.1F;
  float farPlane = 100.0F;
  std::uint32_t projection = 0U;    ///< CameraProjection encoding (0=persp).
  float orthographicSize = 5.0F;    ///< Half-height, world units.
  /// Render layers drawn; like projection, switches to the winner at once.
  std::uint32_t cullingMask = math::kRenderLayersAll;
  /// Render layers drawn over the finished image; switches like cullingMask.
  std::uint32_t overlayMask = 0U;
  float priority = 0.0F;
  /// The view's share the camera gains each second once it is the live one,
  /// and gives up when another is. 0 is at once.
  float blendSpeed = 5.0F;
  float blendWeight = 0.0F; ///< Its share now, from 0 to 1.
  core::Entity ownerEntity = core::kInvalidEntity;
  bool active = false;
};

/// A single active camera shake instance.
struct CameraShakeEntry final {
  float amplitude = 0.1F;
  float frequency = 15.0F;
  float duration = 0.5F;
  float decay = 2.0F;
  float elapsed = 0.0F;
  bool active = false;
};

/// Per-World camera manager: priority stack + camera shake.
///
/// Usage: game logic pushes cameras with priorities. The manager blends toward
/// the highest-priority camera. Camera shakes are applied additively on top.
/// Call evaluate() once per frame to produce the final camera state.
class CameraManager final {
public:
  static constexpr std::size_t kMaxCameras = 16U;
  static constexpr std::size_t kMaxShakes = 8U;

  /// Push a new camera onto the priority stack (or update if owner exists).
  /// Refuses — mutating nothing, so the current evaluated state survives —
  /// an entry with a non-finite vector, priority or blend speed, a negative
  /// blend speed, or a lens that math::camera_lens_is_valid refuses.
  bool push_camera(core::Entity ownerEntity, const CameraEntry &entry,
                   float priority) noexcept;

  /// Pop (remove) the camera owned by the given entity.
  bool pop_camera(core::Entity ownerEntity) noexcept;

  /// Remove any cameras owned by an entity that is being destroyed.
  void on_entity_destroyed(core::Entity entity) noexcept;

  /// Get the raw entry for the highest-priority camera (before shake).
  const CameraEntry *active_camera() const noexcept;

  /// Add a camera shake. Refuses non-finite parameters, a non-positive
  /// duration, and a negative amplitude, frequency, or decay, activating
  /// no slot on refusal.
  bool add_shake(float amplitude, float frequency, float duration,
                 float decay) noexcept;

  /// Evaluate the final camera state for this frame into one struct:
  /// advances blend weights and shake timers by @p dt and writes the pose,
  /// lens, projection kind, and orthographic size the frame renders with.
  /// The first camera after none was live cuts in at full weight rather
  /// than blending from a pose no camera holds. With no time passing (dt 0,
  /// a paused game) a hand-over under way stands still, while a camera that
  /// is fully live is followed, so an edit to it shows, and one with a blend
  /// speed of 0 is still cut to. A null output evaluates nothing (no time
  /// advances).
  void evaluate(float dt, CameraEntry *outCamera) noexcept;

  /// True when the last evaluate cut to its camera: it had no view to come
  /// from, or the whole hand-over fits in that call's time. Whoever draws
  /// views between two evaluates draws none there: no camera stood between.
  bool view_cut() const noexcept { return m_viewCut; }

  /// Drops every hand-over: the next evaluate shows the highest-priority
  /// camera fully live, as it shows a first one. For a view with nothing to
  /// go on from, such as an editor's that is not playing.
  void cut() noexcept;

  /// Clear all cameras and shakes.
  void clear() noexcept;

  /// Number of stacked cameras.
  std::size_t camera_count() const noexcept;

private:
  // Defined only by the test hooks of a build with the tests.
  friend struct CameraManagerTestAccess;

  /// Simple Perlin-like noise hash for shake offsets.
  static float noise1d(float t) noexcept;
  /// Moves each camera's share of the view by `dt` seconds, `live`'s up and
  /// the others' down, and sets m_viewCut; at a cut `live` has all of it.
  void advance_weights(const CameraEntry &live, float dt) noexcept;
  /// Moves the current pose and lens on towards `live` by its share.
  void approach(const CameraEntry &live, float dt) noexcept;
  /// Writes the current blended camera into *out, moved by `shake`.
  void write_current(const math::Vec3 &shake, CameraEntry *out) const noexcept;
  /// Advances every live shake by `dt` seconds, retiring the finished,
  /// and returns their summed offset this frame.
  math::Vec3 advance_shakes(float dt) noexcept;

  CameraEntry m_cameras[kMaxCameras]{};
  CameraShakeEntry m_shakes[kMaxShakes]{};
  /// Interpolated output from the previous evaluate call, used for blending.
  math::Vec3 m_currentPosition = math::Vec3(0.0F, 2.0F, 5.0F);
  math::Vec3 m_currentTarget = math::Vec3(0.0F, 0.0F, 0.0F);
  math::Vec3 m_currentUp = math::Vec3(0.0F, 1.0F, 0.0F);
  float m_currentFov = 1.0471975512F;
  float m_currentNear = 0.1F;
  float m_currentFar = 100.0F;
  float m_currentOrthoSize = 5.0F;
  std::uint32_t m_currentProjection = 0U;
  std::uint32_t m_currentCullingMask = math::kRenderLayersAll;
  std::uint32_t m_currentOverlayMask = 0U;
  /// False while there is no view to hand over from: the next one is a cut.
  bool m_hasEvaluated = false;
  bool m_viewCut = false;
};

} // namespace engine::runtime
