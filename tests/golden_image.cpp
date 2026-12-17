// Implements the golden-image reduction, PNG storage and comparison
// declared in golden_image.h, on stb's PNG reader and writer compiled
// static here so they cannot collide with the engine's own copies.

#include "golden_image.h"

#include "gpu_frame_capture.h"

#include <algorithm>
#include <cmath>
#include <cstddef>
#include <cstdio>
#include <cstdlib>
#include <filesystem>
#include <system_error>

#if defined(__clang__) || defined(__GNUC__)
#pragma GCC diagnostic push
#pragma GCC diagnostic ignored "-Wmissing-field-initializers"
#pragma GCC diagnostic ignored "-Wsign-compare"
#pragma GCC diagnostic ignored "-Wconversion"
#pragma GCC diagnostic ignored "-Wunused-function"
#pragma GCC diagnostic ignored "-Wdeprecated-declarations"
#pragma GCC diagnostic ignored "-Wimplicit-fallthrough"
#pragma GCC diagnostic ignored "-Wunused-parameter"
#pragma GCC diagnostic ignored "-Wcast-qual"
#pragma GCC diagnostic ignored "-Wdouble-promotion"
#pragma GCC diagnostic ignored "-Wshadow"
#elif defined(_MSC_VER)
#pragma warning(push)
#pragma warning(disable : 4996 4244 4505 4100 4456 4457 4245 4701 4703)
#endif
#define STB_IMAGE_STATIC
#define STB_IMAGE_IMPLEMENTATION
#define STBI_ONLY_PNG
#define STBI_NO_STDIO
#include <stb_image.h>
#define STB_IMAGE_WRITE_STATIC
#define STB_IMAGE_WRITE_IMPLEMENTATION
#include <stb_image_write.h>
#if defined(__clang__) || defined(__GNUC__)
#pragma GCC diagnostic pop
#elif defined(_MSC_VER)
#pragma warning(pop)
#endif

namespace engine::tests {

namespace {

/// Rec. 709 luma of one RGB pixel, in levels.
double luma(const std::uint8_t *rgb) noexcept {
  return (0.2126 * rgb[0]) + (0.7152 * rgb[1]) + (0.0722 * rgb[2]);
}

std::FILE *open_file(const char *path, const char *mode) noexcept {
  std::FILE *file = nullptr;
#ifdef _WIN32
  if (fopen_s(&file, path, mode) != 0) {
    file = nullptr;
  }
#else
  file = std::fopen(path, mode);
#endif
  return file;
}

/// The whole file at `path`; empty when it cannot be read.
std::vector<std::uint8_t> read_file(const char *path) {
  std::vector<std::uint8_t> bytes;
  std::FILE *file = open_file(path, "rb");
  if (file == nullptr) {
    return bytes;
  }
  std::uint8_t chunk[4096];
  std::size_t got = 0U;
  while ((got = std::fread(chunk, 1U, sizeof(chunk), file)) > 0U) {
    bytes.insert(bytes.end(), chunk, chunk + got);
  }
  static_cast<void>(std::fclose(file));
  return bytes;
}

void append_png_bytes(void *context, void *data, int size) {
  auto *bytes = static_cast<std::vector<std::uint8_t> *>(context);
  const auto *begin = static_cast<const std::uint8_t *>(data);
  bytes->insert(bytes->end(), begin, begin + size);
}

} // namespace

bool reduce_frame(const CapturedFrame &frame, std::uint32_t width,
                  std::uint32_t height, GoldenImage *out) noexcept {
  *out = GoldenImage{};
  if ((width == 0U) || (height == 0U) || (frame.width < width) ||
      (frame.height < height)) {
    return false;
  }
  out->width = width;
  out->height = height;
  out->rgb.assign(static_cast<std::size_t>(width) * height * 3U, 0U);
  for (std::uint32_t oy = 0U; oy < height; ++oy) {
    const std::uint32_t y0 = (oy * frame.height) / height;
    const std::uint32_t y1 = ((oy + 1U) * frame.height) / height;
    for (std::uint32_t ox = 0U; ox < width; ++ox) {
      const std::uint32_t x0 = (ox * frame.width) / width;
      const std::uint32_t x1 = ((ox + 1U) * frame.width) / width;
      std::uint64_t sum[3] = {0U, 0U, 0U};
      for (std::uint32_t y = y0; y < y1; ++y) {
        for (std::uint32_t x = x0; x < x1; ++x) {
          // BGRA to RGB.
          sum[0] += frame.channel(x, y, 2U);
          sum[1] += frame.channel(x, y, 1U);
          sum[2] += frame.channel(x, y, 0U);
        }
      }
      const std::uint64_t count = static_cast<std::uint64_t>(x1 - x0) *
                                  static_cast<std::uint64_t>(y1 - y0);
      std::uint8_t *pixel =
          &out->rgb[(static_cast<std::size_t>(oy) * width + ox) * 3U];
      for (int c = 0; c < 3; ++c) {
        // Rounded to the nearest level.
        pixel[c] = static_cast<std::uint8_t>((sum[c] + (count / 2U)) / count);
      }
    }
  }
  return true;
}

bool load_golden_png(const char *path, GoldenImage *out) noexcept {
  *out = GoldenImage{};
  const std::vector<std::uint8_t> bytes = read_file(path);
  if (bytes.empty()) {
    return false;
  }
  int width = 0;
  int height = 0;
  int channels = 0;
  stbi_uc *pixels =
      stbi_load_from_memory(bytes.data(), static_cast<int>(bytes.size()),
                            &width, &height, &channels, 3);
  if ((pixels == nullptr) || (channels != 3)) {
    stbi_image_free(pixels);
    return false;
  }
  out->width = static_cast<std::uint32_t>(width);
  out->height = static_cast<std::uint32_t>(height);
  const std::size_t size = static_cast<std::size_t>(width) * height * 3U;
  out->rgb.assign(pixels, pixels + size);
  stbi_image_free(pixels);
  return true;
}

bool write_golden_png(const char *path, const GoldenImage &image) noexcept {
  std::error_code ec{};
  const std::filesystem::path parent =
      std::filesystem::path(path).parent_path();
  if (!parent.empty()) {
    std::filesystem::create_directories(parent, ec);
  }
  std::vector<std::uint8_t> png;
  const int stride = static_cast<int>(image.width) * 3;
  if ((image.width == 0U) ||
      (stbi_write_png_to_func(
           &append_png_bytes, &png, static_cast<int>(image.width),
           static_cast<int>(image.height), 3, image.rgb.data(), stride) == 0)) {
    std::fprintf(stderr, "golden: could not encode %s\n", path);
    return false;
  }
  std::FILE *file = open_file(path, "wb");
  if (file == nullptr) {
    std::fprintf(stderr, "golden: could not open %s\n", path);
    return false;
  }
  const bool written =
      std::fwrite(png.data(), 1U, png.size(), file) == png.size();
  const bool closed = std::fclose(file) == 0;
  if (!written || !closed) {
    std::fprintf(stderr, "golden: could not write %s\n", path);
  }
  return written && closed;
}

bool compare_golden(const GoldenImage &actual, const GoldenImage &expected,
                    double lumaTolerance, GoldenDifference *out) noexcept {
  *out = GoldenDifference{};
  if ((actual.width != expected.width) || (actual.height != expected.height) ||
      (actual.rgb.size() != expected.rgb.size()) || actual.rgb.empty()) {
    return false;
  }
  double channelSum = 0.0;
  for (std::uint32_t y = 0U; y < actual.height; ++y) {
    for (std::uint32_t x = 0U; x < actual.width; ++x) {
      const std::size_t at =
          (static_cast<std::size_t>(y) * actual.width + x) * 3U;
      for (std::size_t c = 0U; c < 3U; ++c) {
        channelSum += std::abs(static_cast<int>(actual.rgb[at + c]) -
                               static_cast<int>(expected.rgb[at + c]));
      }
      const double lumaDelta =
          std::fabs(luma(&actual.rgb[at]) - luma(&expected.rgb[at]));
      if (lumaDelta > out->maxLuma) {
        out->maxLuma = lumaDelta;
        out->worstX = x;
        out->worstY = y;
      }
      if (lumaDelta > lumaTolerance) {
        ++out->pixelsOver;
      }
    }
  }
  out->meanChannel = channelSum / static_cast<double>(actual.rgb.size());
  return true;
}

GoldenImage golden_difference_image(const GoldenImage &actual,
                                    const GoldenImage &expected,
                                    int gain) noexcept {
  GoldenImage diff{};
  if ((actual.rgb.size() != expected.rgb.size()) || actual.rgb.empty()) {
    return diff;
  }
  diff.width = actual.width;
  diff.height = actual.height;
  diff.rgb.resize(actual.rgb.size());
  for (std::size_t i = 0U; i < actual.rgb.size(); ++i) {
    const int delta = std::abs(static_cast<int>(actual.rgb[i]) -
                               static_cast<int>(expected.rgb[i]));
    diff.rgb[i] = static_cast<std::uint8_t>(std::min(delta * gain, 255));
  }
  return diff;
}

} // namespace engine::tests
