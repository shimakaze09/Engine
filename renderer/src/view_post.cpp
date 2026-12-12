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

} // namespace

std::uint32_t grading_lut_cells(int width, int height) noexcept {
  if ((height < 2) || (height > kMaxGradingLutCells) ||
      (width != height * height)) {
    return 0U;
  }
  return static_cast<std::uint32_t>(height);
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
  return out;
}

} // namespace engine::renderer
