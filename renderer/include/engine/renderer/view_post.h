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
};

/// The cell count N of a grading LUT strip `width` x `height` texels
/// across, or 0 when the texture is not a strip of at least 2 cells (its
/// width is not its height squared). Cannot fail.
std::uint32_t grading_lut_cells(int width, int height) noexcept;

/// `settings` with each value brought into its valid range: an unknown
/// operator becomes Aces, a non-finite or non-positive exposure 1, and
/// the strength is clamped to [0, 1] (a non-finite one is 0). Cannot fail.
ViewPostSettings
normalize_view_post_settings(const ViewPostSettings &settings) noexcept;

} // namespace engine::renderer
