// How one view's image is finished after the scene is lit: the display
// transform that maps scene radiance to the screen, the exposure ahead of
// it, and the colour grade after it. A view carries its own, so two
// cameras rendered in one frame can be finished differently.

#pragma once

#include <cstdint>

#include "engine/renderer/texture_handle.h"

namespace engine::renderer {

/// The display transform from scene radiance to display-linear colour,
/// before the sRGB encode. The values are the tonemap shader's operator
/// codes and the r_tonemap_operator cvar's.
enum class TonemapOperator : std::uint8_t {
  Reinhard = 0,
  Aces = 1,
  Uncharted2 = 2,
  /// Khronos PBR Neutral: below the compression knee it leaves a colour's
  /// hue and value where they were authored, so a palette lands on
  /// screen as it was placed.
  Neutral = 3,
};

/// Number of TonemapOperator values.
inline constexpr std::uint32_t kTonemapOperatorCount = 4U;

/// A physically based depth of field: a thin lens of `focalLength`
/// millimetres at f-number `fStop`, focused `focusDistance` metres from
/// the camera, on a full-frame sensor (24 mm high). A point at distance D
/// blurs into a circle of confusion whose diameter on the sensor is
/// (focalLength / fStop) * focalLength * |D - focusDistance| /
/// (D * (focusDistance - focalLength)), as a camera's lens blurs it.
struct DepthOfField final {
  bool enabled = false;
  /// Metres from the camera to the plane in focus, in [0.1, 10000].
  float focusDistance = 10.0F;
  /// The aperture's f-number, in [0.7, 64]: smaller blurs more.
  float fStop = 5.6F;
  /// The lens's focal length in millimetres, in [1, 1000]: longer blurs
  /// more.
  float focalLength = 50.0F;

  friend bool operator==(const DepthOfField &, const DepthOfField &) = default;
};

/// The circle of confusion a lens `dof` makes for an image `heightPixels`
/// tall, as radius(D) = scale * (1 - focusDistance / D) pixels for a point
/// D metres away: positive behind the focus plane, negative in front.
struct CircleOfConfusion final {
  float scale = 0.0F;
  float focusDistance = 10.0F;
};

/// The thin-lens circle of confusion of `dof` (DepthOfField's formula) on
/// a 24 mm sensor for an image `heightPixels` tall. Zero scale for a lens
/// focused at or inside its focal length, which images nothing in focus.
/// Cannot fail.
CircleOfConfusion circle_of_confusion(const DepthOfField &dof,
                                      int heightPixels) noexcept;

/// Motion blur, as a film camera's open shutter smears what moves: each
/// pixel is blurred along its screen-space motion (the camera's, and a
/// moved mesh's own from the velocity pass) over the shutter's share of
/// the frame.
struct MotionBlur final {
  bool enabled = false;
  /// The shutter's share of the frame, in [0, 1]: 0.5 is a 180-degree
  /// shutter (Unreal's Motion Blur Amount).
  float shutter = 0.5F;
  /// The longest smear, as a share of the image's width, in [0, 0.1]
  /// (Unreal's Motion Blur Max is 0.05).
  float maxBlur = 0.05F;

  friend bool operator==(const MotionBlur &, const MotionBlur &) = default;
};

/// One view's finishing settings. Plain data, copied per view.
struct ViewPostSettings final {
  TonemapOperator tonemap = TonemapOperator::Aces;
  /// Multiplies scene radiance before the display transform: the manual
  /// exposure, or the compensation on top of the adapted one while
  /// r_auto_exposure is on. Finite and positive.
  float exposure = 1.0F;
  /// A colour-grading LUT strip, or kInvalidTextureHandle for no grade.
  /// The strip lays N cells of N x N texels side by side (N*N wide, N
  /// high); blue picks the cell, red runs across it and green down it,
  /// and each texel holds the display-encoded colour its own coordinates
  /// map to. A texture of any other shape grades nothing. The caller
  /// keeps the texture loaded for as long as it passes the handle.
  TextureHandle gradingLut = kInvalidTextureHandle;
  /// How much of the grade replaces the ungraded colour, from 0 (none)
  /// to 1 (all of it).
  float gradingStrength = 1.0F;
  /// A second look the image blends toward by `lookBlend`, in [0, 1]: the
  /// display transform and grade above give one display colour, these
  /// another, and the two are mixed, so two looks with different
  /// transforms or LUTs blend as one image would through each (a Post
  /// Volume's edge, a camera hand-over). 0 shows the first look alone.
  TonemapOperator lookTonemap = TonemapOperator::Aces;
  TextureHandle lookGradingLut = kInvalidTextureHandle;
  float lookGradingStrength = 0.0F;
  float lookBlend = 0.0F;
  /// The lens blur ahead of bloom and the tonemap; off by default.
  DepthOfField depthOfField{};
  /// The shutter's blur after the lens blur; off by default.
  MotionBlur motionBlur{};
};

/// The cell count N of a grading LUT strip `width` x `height` texels
/// across, or 0 when the texture is not a strip of at least 2 cells (its
/// width is not its height squared). Cannot fail.
std::uint32_t grading_lut_cells(int width, int height) noexcept;

/// Whether every depth-of-field value is in the range DepthOfField gives.
/// NaN fails every comparison, so it is refused too. Cannot fail.
bool depth_of_field_is_valid(const DepthOfField &dof) noexcept;

/// `dof` with each value clamped into its range; a non-finite value takes
/// its default. Cannot fail.
DepthOfField clamp_depth_of_field(const DepthOfField &dof) noexcept;

/// Whether every motion-blur value is in the range MotionBlur gives. NaN
/// fails every comparison, so it is refused too. Cannot fail.
bool motion_blur_is_valid(const MotionBlur &blur) noexcept;

/// `blur` with each value clamped into its range; a non-finite value takes
/// its default. Cannot fail.
MotionBlur clamp_motion_blur(const MotionBlur &blur) noexcept;

/// `settings` with each value brought into its valid range: an unknown
/// operator becomes Aces, a non-finite or non-positive exposure 1, the
/// strength is clamped to [0, 1] (a non-finite one is 0), and the depth of
/// field and motion blur are clamped (clamp_depth_of_field,
/// clamp_motion_blur). Cannot fail.
ViewPostSettings
normalize_view_post_settings(const ViewPostSettings &settings) noexcept;

} // namespace engine::renderer
