// Implements the Post Profile editor's range clamp declared in
// editor_post_profile_edit.h.

#include "editor_post_profile_edit.h"

#include <algorithm>
#include <cmath>

namespace engine::editor {

void clamp_post_profile(runtime::PostProfile *profile) noexcept {
  if (profile == nullptr) {
    return;
  }
  if (static_cast<std::uint32_t>(profile->tonemap) >=
      renderer::kTonemapOperatorCount) {
    profile->tonemap = renderer::TonemapOperator::Aces;
  }
  profile->exposure = std::isfinite(profile->exposure)
                          ? std::clamp(profile->exposure,
                                       runtime::kMinPostExposure,
                                       runtime::kMaxPostExposure)
                          : 1.0F;
  profile->gradingStrength =
      std::isfinite(profile->gradingStrength)
          ? std::clamp(profile->gradingStrength, 0.0F, 1.0F)
          : 1.0F;
  profile->depthOfField = renderer::clamp_depth_of_field(profile->depthOfField);
  profile->motionBlur = renderer::clamp_motion_blur(profile->motionBlur);
}

} // namespace engine::editor
