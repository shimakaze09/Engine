// Holds a rendered frame against a stored reference for the golden-image
// suites: the frame is box-filtered down to a fixed small size, so the
// reference stays a few kilobytes and a rasterizer's last-bit rounding
// averages away, and is then compared channel by channel and block by
// block in luma. A failed comparison writes the reduced frame and an
// amplified difference image where CI keeps them.

#pragma once

#include <cstdint>
#include <vector>

namespace engine::tests {

struct CapturedFrame;

/// A reduced frame: tightly packed RGB rows, top row first.
struct GoldenImage final {
  std::uint32_t width = 0U;
  std::uint32_t height = 0U;
  std::vector<std::uint8_t> rgb;
};

/// Averages `frame` down to `width` x `height`, each output pixel the mean
/// of the source block it covers. False, leaving `out` empty, when the
/// frame is smaller than the output.
bool reduce_frame(const CapturedFrame &frame, std::uint32_t width,
                  std::uint32_t height, GoldenImage *out) noexcept;

/// Reads an 8-bit RGB PNG. False when the file is missing or is anything
/// else.
bool load_golden_png(const char *path, GoldenImage *out) noexcept;

/// Writes `image` as an RGB PNG at `path`, creating its folder. False, with
/// the reason printed, when it cannot.
bool write_golden_png(const char *path, const GoldenImage &image) noexcept;

/// How far a frame is from its reference, in 8-bit levels.
struct GoldenDifference final {
  /// The mean absolute difference over every pixel and channel.
  double meanChannel = 0.0;
  /// The largest luma difference of any one pixel, and where it is.
  double maxLuma = 0.0;
  std::uint32_t worstX = 0U;
  std::uint32_t worstY = 0U;
  /// Pixels whose luma differs by more than the per-pixel tolerance.
  std::uint32_t pixelsOver = 0U;
};

/// Compares two reduced frames of the same size; `lumaTolerance` decides
/// which pixels count toward pixelsOver. False when the sizes differ.
bool compare_golden(const GoldenImage &actual, const GoldenImage &expected,
                    double lumaTolerance, GoldenDifference *out) noexcept;

/// The per-pixel absolute difference of two same-sized reduced frames,
/// amplified by `gain` and clamped, for a person to look at.
GoldenImage golden_difference_image(const GoldenImage &actual,
                                    const GoldenImage &expected,
                                    int gain) noexcept;

} // namespace engine::tests
