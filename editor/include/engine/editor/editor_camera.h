// Declares editor camera types and APIs for the Engine editor tool.

#pragma once

#include "engine/math/mat4.h"
#include "engine/math/ray.h"
#include "engine/math/vec3.h"
#include "engine/renderer/camera.h"

namespace engine::editor {

/// The part of a 3D view a 2D view replaces, kept to come back to.
struct EditorView3D final {
  float yaw = 0.0F;   // radians
  float pitch = 0.3F; // radians
  bool orthographic = false;
};

/// Orbit/pan/zoom camera state for the editor viewport.
struct EditorCamera final {
  math::Vec3 target = math::Vec3(0.0F, 0.0F, 0.0F);
  float yaw = 0.0F;      // radians
  float pitch = 0.3F;    // radians (slight downward look)
  float distance = 8.0F; // distance from target
  // Metres per second while flying (fly_editor_camera). A saved
  // preference.
  float flySpeed = 5.0F;
  /// A parallel projection whose half-height is the perspective view's
  /// at the target, so switching keeps the target's scale and the zoom
  /// still moves the distance. Always set while view2D is.
  bool orthographic = false;
  /// A 2D view, as Unity's Scene view 2D mode: orthographic, looking down
  /// -Z at the XY plane with +X right and +Y up, its orbit locked. Change
  /// it through set_editor_camera_2d, which keeps the 3D view in saved3D.
  bool view2D = false;
  /// The 3D view the 2D view replaced, restored when it ends.
  EditorView3D saved3D{};

  static constexpr float kMinPitch = -1.5F;
  static constexpr float kMaxPitch = 1.5F;
  static constexpr float kMinDistance = 0.5F;
  // Far enough to frame a kilometre-wide selection; the clip planes
  // follow the distance (editor_camera_state).
  static constexpr float kMaxDistance = 1000.0F;
  static constexpr float kMinFlySpeed = 0.01F;
  static constexpr float kMaxFlySpeed = 100.0F;
};

/// One frame of flythrough input: the right mouse button is held.
struct FlyInput final {
  float lookX = 0.0F; // mouse pixels this frame, +x right
  float lookY = 0.0F; // mouse pixels this frame, +y down
  int forward = 0;    // W minus S
  int right = 0;      // D minus A
  int up = 0;         // E minus Q
  bool boost = false; // Shift: four times as fast
  int wheel = 0;      // wheel notches: each scales the speed by 1.2
};

/// Flies the camera for `seconds`, as Unity's Scene view flythrough and
/// Godot's freelook do. The mouse turns the view about the eye, which
/// stays put, and the keys move eye and orbit target together along the
/// view (forward, right) and the world's up axis at flySpeed, clamped to
/// [kMinFlySpeed, kMaxFlySpeed]. The orbit distance is unchanged, so
/// releasing the button orbits about a point ahead of the eye.
void fly_editor_camera(EditorCamera &camera, const FlyInput &input,
                       float seconds) noexcept;

/// Update the orbit camera from mouse input in the scene viewport.
/// deltaX/deltaY: mouse pixel deltas. scrollDelta: mouse wheel ticks.
/// orbit: Alt+LMB held. pan: Alt+MMB held. In a 2D view an orbit drag
/// pans, as the orbit is locked there.
void update_editor_camera(EditorCamera &camera, int deltaX, int deltaY,
                          int scrollDelta, bool orbit, bool pan) noexcept;

/// Makes the view orthographic or perspective. False, with the camera
/// unchanged, in a 2D view, which is always orthographic. Pure.
bool set_editor_camera_orthographic(EditorCamera &camera,
                                    bool orthographic) noexcept;

/// Starts or ends a 2D view. Starting keeps the yaw, pitch and
/// projection in saved3D and looks down -Z orthographically; ending
/// restores them. The target and distance carry over both ways, so the
/// view stays on the same spot at the same scale. Starting a 2D view
/// that is on, or ending one that is off, changes nothing. Pure.
void set_editor_camera_2d(EditorCamera &camera, bool view2D) noexcept;

/// Whether a right-button drag flies the camera: only in a perspective
/// view. In an orthographic one it orbits, as Unity's Scene view does,
/// since moving along a parallel view changes nothing on screen; in 2D
/// it pans (update_editor_camera). Pure.
bool editor_camera_flies(const EditorCamera &camera) noexcept;

/// Convert the editor camera's spherical coordinates to a CameraState.
/// Its clip planes follow the orbit distance d: near max(0.1, 0.0025 d)
/// and far max(100, 2.5 d), so the target stays in view at every zoom and
/// far:near never exceeds 1000. An orthographic camera keeps the same eye
/// and planes and takes the half-height d tan(fov / 2), what the
/// perspective view spans at the target.
renderer::CameraState editor_camera_state(const EditorCamera &camera) noexcept;

/// The world-space ray through a viewport point, (ndcX, ndcY) in [-1, 1]
/// with +y up, unprojected through `view` and `projection`: it starts on
/// the near plane and its direction reaches the far plane.
/// `depthZeroToOne` names the projection's clip depth range, [0, 1] on
/// D3D, Metal and Vulkan and [-1, 1] on GL, so the near plane is found
/// under either. False when the matrices are singular.
bool viewport_ray(const math::Mat4 &view, const math::Mat4 &projection,
                  bool depthZeroToOne, float ndcX, float ndcY,
                  math::Ray *out) noexcept;

/// The frustum's eight world-space corners: the near quad, then the far
/// quad, each bottom-left, bottom-right, top-right, top-left. Same
/// conventions as viewport_ray; false when the matrices are singular.
bool frustum_corners(const math::Mat4 &view, const math::Mat4 &projection,
                     bool depthZeroToOne, math::Vec3 (&out)[8]) noexcept;

} // namespace engine::editor
