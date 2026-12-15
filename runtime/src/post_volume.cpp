// Implements the Post Process Volume rules declared in post_volume.h.

#include "engine/runtime/post_volume.h"

#include <algorithm>
#include <cmath>

namespace engine::runtime {

namespace {

bool finite_at_least_zero(float value) noexcept {
  return std::isfinite(value) && (value >= 0.0F);
}

float lerp(float a, float b, float t) noexcept { return a + ((b - a) * t); }

/// How far `position` lies outside the box `placement` puts `half` around,
/// in metres along the box's own axes; 0 inside.
float distance_outside(const math::Mat4 &placement, const math::Vec3 &half,
                       const math::Vec3 &position) noexcept {
  const math::Vec3 centre(placement.columns[3].x, placement.columns[3].y,
                          placement.columns[3].z);
  const math::Vec3 offset = math::sub(position, centre);
  const float halves[3] = {half.x, half.y, half.z};
  float squared = 0.0F;
  for (int axis = 0; axis < 3; ++axis) {
    const math::Vec4 &column = placement.columns[axis];
    const math::Vec3 scaled(column.x, column.y, column.z);
    const float scale = math::length(scaled);
    if (scale <= 0.0F) {
      return 0.0F;
    }
    const float along = std::fabs(math::dot(offset, scaled) / scale);
    const float past = std::max(along - (halves[axis] * scale), 0.0F);
    squared += past * past;
  }
  return std::sqrt(squared);
}

/// `over`'s settings past half the weight, `under`'s before it.
template <typename T>
const T &by_half(const T &under, const T &over, float weight) noexcept {
  return (weight >= 0.5F) ? over : under;
}

renderer::DepthOfField blend_dof(const renderer::DepthOfField &a,
                                 const renderer::DepthOfField &b,
                                 float t) noexcept {
  if (a.enabled != b.enabled) {
    return by_half(a, b, t);
  }
  renderer::DepthOfField out = a;
  out.focusDistance = lerp(a.focusDistance, b.focusDistance, t);
  out.fStop = lerp(a.fStop, b.fStop, t);
  out.focalLength = lerp(a.focalLength, b.focalLength, t);
  return out;
}

renderer::MotionBlur blend_motion_blur(const renderer::MotionBlur &a,
                                       const renderer::MotionBlur &b,
                                       float t) noexcept {
  if (a.enabled != b.enabled) {
    return by_half(a, b, t);
  }
  renderer::MotionBlur out = a;
  out.shutter = lerp(a.shutter, b.shutter, t);
  out.maxBlur = lerp(a.maxBlur, b.maxBlur, t);
  return out;
}

bool grades(const renderer::ViewPostSettings &look) noexcept {
  return look.gradingLut != renderer::kInvalidTextureHandle;
}

/// Copies `from`'s look, its transform, grade and any second look, into
/// `out`.
void take_look(const renderer::ViewPostSettings &from,
               renderer::ViewPostSettings *out) noexcept {
  out->tonemap = from.tonemap;
  out->gradingLut = from.gradingLut;
  out->gradingStrength = from.gradingStrength;
  out->lookTonemap = from.lookTonemap;
  out->lookGradingLut = from.lookGradingLut;
  out->lookGradingStrength = from.lookGradingStrength;
  out->lookBlend = from.lookBlend;
}

/// The looks of `under` and `over` blended by `t` into `out`. One
/// transform and at most one LUT between them blend as one look, the
/// grade's strength fading (a side with no grade counts as strength 0),
/// which is what mixing the two graded images would give. Two transforms
/// or two LUTs become two looks the tonemap pass mixes. A side that
/// already carries two looks cannot take a third: the side with the
/// larger share is taken whole.
void blend_looks(const renderer::ViewPostSettings &under,
                 const renderer::ViewPostSettings &over, float t,
                 renderer::ViewPostSettings *out) noexcept {
  if ((under.lookBlend > 0.0F) || (over.lookBlend > 0.0F)) {
    take_look(by_half(under, over, t), out);
    return;
  }
  const bool twoLuts =
      grades(under) && grades(over) && (under.gradingLut != over.gradingLut);
  if ((under.tonemap == over.tonemap) && !twoLuts) {
    out->gradingLut = grades(over) ? over.gradingLut : under.gradingLut;
    out->gradingStrength = lerp(grades(under) ? under.gradingStrength : 0.0F,
                                grades(over) ? over.gradingStrength : 0.0F, t);
    return;
  }
  take_look(under, out);
  out->lookTonemap = over.tonemap;
  out->lookGradingLut = over.gradingLut;
  out->lookGradingStrength = grades(over) ? over.gradingStrength : 0.0F;
  out->lookBlend = t;
}

} // namespace

bool post_volume_is_valid(const PostVolumeComponent &volume) noexcept {
  return finite_at_least_zero(volume.halfExtents.x) &&
         finite_at_least_zero(volume.halfExtents.y) &&
         finite_at_least_zero(volume.halfExtents.z) &&
         finite_at_least_zero(volume.blendDistance) &&
         std::isfinite(volume.priority) && (volume.weight >= 0.0F) &&
         (volume.weight <= 1.0F);
}

float post_volume_weight(const PostVolumeComponent &volume,
                         const math::Mat4 &placement,
                         const math::Vec3 &position) noexcept {
  if (volume.global) {
    return volume.weight;
  }
  const float outside =
      distance_outside(placement, volume.halfExtents, position);
  if (outside <= 0.0F) {
    return volume.weight;
  }
  if (outside >= volume.blendDistance) {
    return 0.0F;
  }
  return volume.weight * (1.0F - (outside / volume.blendDistance));
}

renderer::ViewPostSettings
blend_view_post(const renderer::ViewPostSettings &under,
                const renderer::ViewPostSettings &over, float weight) noexcept {
  const float t = std::clamp(weight, 0.0F, 1.0F);
  renderer::ViewPostSettings out = under;
  out.exposure =
      std::exp2(lerp(std::log2(under.exposure), std::log2(over.exposure), t));
  blend_looks(under, over, t, &out);
  out.depthOfField = blend_dof(under.depthOfField, over.depthOfField, t);
  out.motionBlur = blend_motion_blur(under.motionBlur, over.motionBlur, t);
  return out;
}

} // namespace engine::runtime
