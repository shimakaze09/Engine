// Implements the view finishing-settings helpers declared in
// engine/renderer/view_post.h: the grading LUT shape check and the range
// normalization the flush applies before it binds a view's settings.

#include "engine/renderer/view_post.h"

#include <algorithm>
#include <cmath>

namespace engine::renderer {

namespace {

/// The largest cell count accepted. A 64-cell strip is 4096 texels wide,
/// the widest 2D texture every supported backend creates; grading tools
/// export 16, 32 or 64.
constexpr int kMaxGradingLutCells = 64;

// The depth of field's ranges (DepthOfField's comments): a focus nearer
// than ten centimetres or past ten kilometres, an aperture outside what
// lenses are made with, or a focal length outside macro to supertelephoto
// is a typo, not a lens.
constexpr float kMinFocusDistance = 0.1F;
constexpr float kMaxFocusDistance = 10000.0F;
constexpr float kMinFStop = 0.7F;
constexpr float kMaxFStop = 64.0F;
constexpr float kMinFocalLength = 1.0F;
constexpr float kMaxFocalLength = 1000.0F;

// The motion blur's ranges: no shutter is open longer than the frame, and
// a smear past a tenth of the image is no longer read as motion.
constexpr float kMaxShutter = 1.0F;
constexpr float kMaxMotionBlur = 0.1F;

/// A full-frame sensor's height, in metres.
constexpr float kSensorHeight = 0.024F;

/// `value` clamped to [min, max], or `fallback` when it is not finite.
float clamp_or(float value, float min, float max, float fallback) noexcept {
  return std::isfinite(value) ? std::clamp(value, min, max) : fallback;
}

} // namespace

std::uint32_t grading_lut_cells(int width, int height) noexcept {
  if ((height < 2) || (height > kMaxGradingLutCells) ||
      (width != height * height)) {
    return 0U;
  }
  return static_cast<std::uint32_t>(height);
}

bool depth_of_field_is_valid(const DepthOfField &dof) noexcept {
  return (dof.focusDistance >= kMinFocusDistance) &&
         (dof.focusDistance <= kMaxFocusDistance) && (dof.fStop >= kMinFStop) &&
         (dof.fStop <= kMaxFStop) && (dof.focalLength >= kMinFocalLength) &&
         (dof.focalLength <= kMaxFocalLength);
}

DepthOfField clamp_depth_of_field(const DepthOfField &dof) noexcept {
  const DepthOfField defaults{};
  DepthOfField out = dof;
  out.focusDistance = clamp_or(dof.focusDistance, kMinFocusDistance,
                               kMaxFocusDistance, defaults.focusDistance);
  out.fStop = clamp_or(dof.fStop, kMinFStop, kMaxFStop, defaults.fStop);
  out.focalLength = clamp_or(dof.focalLength, kMinFocalLength,
                             kMaxFocalLength, defaults.focalLength);
  return out;
}

bool motion_blur_is_valid(const MotionBlur &blur) noexcept {
  return (blur.shutter >= 0.0F) && (blur.shutter <= kMaxShutter) &&
         (blur.maxBlur >= 0.0F) && (blur.maxBlur <= kMaxMotionBlur);
}

MotionBlur clamp_motion_blur(const MotionBlur &blur) noexcept {
  const MotionBlur defaults{};
  MotionBlur out = blur;
  out.shutter = clamp_or(blur.shutter, 0.0F, kMaxShutter, defaults.shutter);
  out.maxBlur = clamp_or(blur.maxBlur, 0.0F, kMaxMotionBlur, defaults.maxBlur);
  return out;
}

CircleOfConfusion circle_of_confusion(const DepthOfField &dof,
                                      int heightPixels) noexcept {
  const DepthOfField lens = clamp_depth_of_field(dof);
  CircleOfConfusion coc{};
  coc.focusDistance = lens.focusDistance;
  const float focal = lens.focalLength * 0.001F;
  const float aperture = focal / lens.fStop;
  if ((lens.focusDistance <= focal) || (heightPixels <= 0)) {
    return coc;
  }
  // Diameter on the sensor: aperture * focal * (1 - S / D) / (S - focal),
  // in metres; to pixels across the sensor's height, halved to a radius.
  coc.scale = (aperture * focal / (lens.focusDistance - focal)) /
              kSensorHeight * static_cast<float>(heightPixels) * 0.5F;
  return coc;
}

ViewPostSettings
normalize_view_post_settings(const ViewPostSettings &settings) noexcept {
  ViewPostSettings out = settings;
  if (static_cast<std::uint32_t>(out.tonemap) >= kTonemapOperatorCount) {
    out.tonemap = TonemapOperator::Aces;
  }
  if (!std::isfinite(out.exposure) || (out.exposure <= 0.0F)) {
    out.exposure = 1.0F;
  }
  out.gradingStrength = std::isfinite(out.gradingStrength)
                            ? std::clamp(out.gradingStrength, 0.0F, 1.0F)
                            : 0.0F;
  if (static_cast<std::uint32_t>(out.lookTonemap) >= kTonemapOperatorCount) {
    out.lookTonemap = TonemapOperator::Aces;
  }
  out.lookGradingStrength =
      std::isfinite(out.lookGradingStrength)
          ? std::clamp(out.lookGradingStrength, 0.0F, 1.0F)
          : 0.0F;
  out.lookBlend = std::isfinite(out.lookBlend)
                      ? std::clamp(out.lookBlend, 0.0F, 1.0F)
                      : 0.0F;
  out.depthOfField = clamp_depth_of_field(out.depthOfField);
  out.motionBlur = clamp_motion_blur(out.motionBlur);
  return out;
}

} // namespace engine::renderer
