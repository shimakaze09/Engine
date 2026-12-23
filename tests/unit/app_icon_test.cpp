// Verifies the engine's icon: its shapes (engine/core/app_icon.h) fit
// together, its raster puts each face, the open side and the clear corners
// where the shapes say at every size and margin and refuses what it cannot
// draw, and the icon files tools/app_icon writes hold every picture each
// platform reads, whole and at its size.

#include "engine/core/app_icon.h"

#include <cmath>
#include <cstddef>
#include <cstdint>
#include <cstring>
#include <iterator>
#include <limits>
#include <vector>

#include "../test_harness.h"
#include "icon_files.h"

namespace {

using namespace engine::core;
using Bytes = std::vector<std::uint8_t>;

engine::tests::TestContext g_tests;

void check(bool condition, const char *name) noexcept {
  g_tests.check(condition, name);
}

/// Twice the signed area `points` enclose: positive for clockwise as seen,
/// y being down.
double doubled_area(const AppIconPoint *points, int count) noexcept {
  double sum = 0.0;
  for (int i = 0; i < count; ++i) {
    const AppIconPoint &a = points[i];
    const AppIconPoint &b = points[(i + 1) % count];
    sum += (static_cast<double>(a.x) * static_cast<double>(b.y)) -
           (static_cast<double>(b.x) * static_cast<double>(a.y));
  }
  return sum;
}

void check_shapes() noexcept {
  double facets = 0.0;
  bool clockwise = true;
  for (const AppIconFacet &facet : kAppIconFacets) {
    const double area = doubled_area(facet.points, facet.pointCount);
    clockwise = clockwise && (area > 0.0);
    facets += area;
  }
  const double outline = doubled_area(
      kAppIconOutline, static_cast<int>(std::size(kAppIconOutline)));
  check(clockwise && (outline > 0.0),
        "every face and the outline run clockwise");
  // The points are floats: each area is off by a few rounding steps of 1.
  check(std::fabs(outline - facets) < 1.0e-5,
        "the outline encloses the faces, with no gap and no overlap");
}

Bytes raster(int side, float margin) {
  Bytes pixels(static_cast<std::size_t>(side) * static_cast<std::size_t>(side) *
               4U);
  return raster_app_icon(side, margin, pixels.data(), pixels.size()) ? pixels
                                                                     : Bytes{};
}

const std::uint8_t *pixel(const Bytes &pixels, int side, int x,
                          int y) noexcept {
  return &pixels[(
      ((static_cast<std::size_t>(y) * static_cast<std::size_t>(side)) +
       static_cast<std::size_t>(x)) *
      4U)];
}

/// Whether the pixel holding the tile's point (`u`, `v`) is the tile's
/// gradient there taken `white` of the way to white.
bool has_colour(const Bytes &pixels, int side, AppIconPoint at,
                float white) noexcept {
  const int x = static_cast<int>(at.x * static_cast<float>(side));
  const int y = static_cast<int>(at.y * static_cast<float>(side));
  const float u = (static_cast<float>(x) + 0.5F) / static_cast<float>(side);
  const float v = (static_cast<float>(y) + 0.5F) / static_cast<float>(side);
  const float along = (u * app_icon::kGradientX) + (v * app_icon::kGradientY);
  const std::uint8_t *shown = pixel(pixels, side, x, y);
  for (int channel = 0; channel < 3; ++channel) {
    const int shift = 16 - (8 * channel);
    const auto light =
        static_cast<float>((app_icon::kTileLight >> shift) & 0xFFU);
    const auto dark =
        static_cast<float>((app_icon::kTileDark >> shift) & 0xFFU);
    const float tile = light + ((dark - light) * along);
    const float expected = tile + ((255.0F - tile) * white);
    // The pixel is the mean of its samples, which for a linear gradient is
    // its middle's colour, rounded to a whole step.
    if (std::fabs(static_cast<float>(shown[channel]) - expected) > 0.51F) {
      return false;
    }
  }
  return shown[3] == 255U;
}

void check_faces() {
  constexpr int kSide = 256;
  const Bytes pixels = raster(kSide, 0.0F);
  check(!pixels.empty(), "the icon is drawn at 256 pixels");
  if (pixels.empty()) {
    return;
  }
  bool faces = true;
  for (const AppIconFacet &facet : kAppIconFacets) {
    AppIconPoint middle{};
    for (int i = 0; i < facet.pointCount; ++i) {
      middle.x += facet.points[i].x / static_cast<float>(facet.pointCount);
      middle.y += facet.points[i].y / static_cast<float>(facet.pointCount);
    }
    faces = faces && has_colour(pixels, kSide, middle, facet.white);
  }
  check(faces, "each face shows the tile under its own white");
  const AppIconPoint top = app_icon::corner(1, app_icon::kRadius);
  const AppIconPoint bottom = app_icon::corner(2, app_icon::kRadius);
  const AppIconPoint open{top.x - (app_icon::kStroke * 0.5F),
                          (top.y + bottom.y) * 0.5F};
  check(has_colour(pixels, kSide, open, 0.0F),
        "the right side is open, which makes the hexagon an E");
  const int last = kSide - 1;
  check((pixel(pixels, kSide, 0, 0)[3] == 0U) &&
            (pixel(pixels, kSide, last, 0)[3] == 0U) &&
            (pixel(pixels, kSide, 0, last)[3] == 0U) &&
            (pixel(pixels, kSide, last, last)[3] == 0U),
        "the tile's corners are clear");
  check((pixel(pixels, kSide, kSide / 2, 0)[3] == 255U) &&
            (pixel(pixels, kSide, 0, kSide / 2)[3] == 255U),
        "without a margin the tile reaches the edges");
}

void check_small_and_margin() {
  // The smallest icon a title bar shows, where a blurred stroke would lose
  // the letter. Along the arm's row the upright is columns 3 and 4 and the
  // arm starts at 5; across column 7 the arm is rows 7 and 8.
  const Bytes small = raster(16, 0.0F);
  const float upright = kAppIconFacets[2].white;
  const float arm = kAppIconFacets[5].white;
  const float alongRow[] = {0.0F, upright, upright, arm};
  const float downColumn[] = {0.0F, arm, arm, 0.0F};
  bool columns = !small.empty();
  bool rows = !small.empty();
  for (int i = 0; columns && rows && (i < 4); ++i) {
    const float x = (static_cast<float>(2 + i) + 0.5F) / 16.0F;
    const float y = (static_cast<float>(6 + i) + 0.5F) / 16.0F;
    columns = has_colour(small, 16, {x, 7.5F / 16.0F}, alongRow[i]);
    rows = has_colour(small, 16, {7.5F / 16.0F, y}, downColumn[i]);
  }
  check(columns, "at 16 pixels the upright is two whole columns");
  check(rows, "at 16 pixels the middle arm is two whole rows");
  constexpr int kSide = 64;
  const Bytes inset = raster(kSide, 0.25F);
  check(!inset.empty() && (pixel(inset, kSide, 15, 32)[3] == 0U) &&
            (pixel(inset, kSide, 16, 32)[3] == 255U) &&
            (pixel(inset, kSide, 47, 32)[3] == 255U) &&
            (pixel(inset, kSide, 48, 32)[3] == 0U),
        "a quarter margin leaves the tile the middle half");
}

void check_refusals() {
  constexpr std::size_t kBytes = std::size_t{4U} * 16U * 16U;
  Bytes pixels(kBytes, std::uint8_t{0x5AU});
  const Bytes before = pixels;
  std::uint8_t *out = pixels.data();
  const float nan = std::numeric_limits<float>::quiet_NaN();
  check(!raster_app_icon(0, 0.0F, out, kBytes) &&
            !raster_app_icon(-16, 0.0F, out, kBytes) &&
            !raster_app_icon(kMaxAppIconSide + 1, 0.0F, out, SIZE_MAX),
        "a side out of range is refused");
  check(!raster_app_icon(16, -0.1F, out, kBytes) &&
            !raster_app_icon(16, 0.5F, out, kBytes) &&
            !raster_app_icon(16, nan, out, kBytes),
        "a margin that leaves no tile is refused");
  check(!raster_app_icon(16, 0.0F, out, kBytes - 1U) &&
            !raster_app_icon(16, 0.0F, nullptr, kBytes),
        "a buffer too small is refused");
  check(pixels == before, "a refusal writes nothing");
  check(raster_app_icon(16, 0.0F, out, kBytes) && (pixels != before),
        "a buffer of the exact size is enough");
}

/// Reads `count` bytes of `file` at `at`, lowest first; 0 past the end.
std::uint32_t little(const Bytes &file, std::size_t at, int count) noexcept {
  std::uint32_t value = 0U;
  for (int i = 0; i < count; ++i) {
    const std::size_t byte = at + static_cast<std::size_t>(i);
    value |= (byte < file.size())
                 ? (static_cast<std::uint32_t>(file[byte]) << (8 * i))
                 : 0U;
  }
  return value;
}

std::uint32_t big(const Bytes &file, std::size_t at) noexcept {
  std::uint32_t value = 0U;
  for (std::size_t i = 0U; i < 4U; ++i) {
    value = (value << 8U) |
            ((at + i) < file.size() ? std::uint32_t{file[at + i]} : 0U);
  }
  return value;
}

/// Whether a PNG `side` pixels square starts at `at`: the signature, then
/// the header chunk's width and height.
bool png_at(const Bytes &file, std::size_t at, std::uint32_t side) noexcept {
  constexpr std::uint8_t kSignature[] = {0x89U, 'P',  'N',   'G',
                                         '\r',  '\n', 0x1AU, '\n'};
  return ((at + 24U) <= file.size()) &&
         (std::memcmp(&file[at], kSignature, sizeof(kSignature)) == 0) &&
         (big(file, at + 16U) == side) && (big(file, at + 20U) == side);
}

/// Whether the bitmap at `at`, `length` bytes, is the icon `side` pixels
/// square: its header, then the raster's rows from the bottom as blue,
/// green, red and alpha, then a mask bit for each clear pixel.
bool bitmap_at(const Bytes &file, std::size_t at, std::size_t length,
               int side) {
  constexpr std::size_t kHeader = 40U;
  const auto across = static_cast<std::size_t>(side);
  const std::size_t stride = ((across + 31U) / 32U) * 4U;
  const std::size_t colours = across * across * 4U;
  if ((length != (kHeader + colours + (stride * across))) ||
      ((at + length) > file.size()) || (little(file, at, 4) != kHeader) ||
      (little(file, at + 4U, 4) != across) ||
      (little(file, at + 8U, 4) != (across * 2U)) ||
      (little(file, at + 14U, 2) != 32U) || (little(file, at + 16U, 4) != 0U)) {
    return false;
  }
  const Bytes pixels = raster(side, 0.0F);
  for (int y = 0; y < side; ++y) {
    const auto row = static_cast<std::size_t>(side - 1 - y);
    for (int x = 0; x < side; ++x) {
      const std::uint8_t *shown = pixel(pixels, side, x, y);
      const auto column = static_cast<std::size_t>(x);
      const std::uint8_t *held =
          &file[at + kHeader + (((row * across) + column) * 4U)];
      const std::uint8_t bits =
          file[at + kHeader + colours + (row * stride) + (column / 8U)];
      const bool masked = ((bits >> (7U - (column % 8U))) & 1U) != 0U;
      if ((held[0] != shown[2]) || (held[1] != shown[1]) ||
          (held[2] != shown[0]) || (held[3] != shown[3]) ||
          (masked != (shown[3] == 0U))) {
        return false;
      }
    }
  }
  return true;
}

void check_windows_file() {
  const Bytes file = engine::tools::app_icon_ico();
  constexpr std::uint32_t kSides[] = {16U, 20U, 24U,  32U, 40U,
                                      48U, 64U, 128U, 256U};
  check((little(file, 0U, 2) == 0U) && (little(file, 2U, 2) == 1U) &&
            (little(file, 4U, 2) == std::size(kSides)),
        "the .ico lists its nine pictures");
  std::size_t next = 6U + (16U * std::size(kSides));
  bool whole = true;
  for (std::size_t i = 0U; i < std::size(kSides); ++i) {
    const std::size_t entry = 6U + (16U * i);
    // A byte holds up to 255, so the format writes 256 as 0.
    const std::uint32_t written = kSides[i] % 256U;
    const std::size_t length = little(file, entry + 8U, 4);
    whole = whole && (little(file, entry, 1) == written) &&
            (little(file, entry + 1U, 1) == written) &&
            (little(file, entry + 6U, 2) == 32U) &&
            (little(file, entry + 12U, 4) == next) &&
            ((kSides[i] < 256U)
                 ? bitmap_at(file, next, length, static_cast<int>(kSides[i]))
                 : png_at(file, next, kSides[i]));
    next += length;
  }
  check(whole, "each picture of the .ico is the icon at its size");
  check(next == file.size(), "the .ico ends with its last picture");
  check(file == engine::tools::app_icon_ico(),
        "the .ico is the same every time");
}

void check_apple_file() {
  const Bytes file = engine::tools::app_icon_icns();
  struct Picture final {
    const char *type;
    std::uint32_t side;
  };
  constexpr Picture kPictures[] = {
      {"ic11", 32U},  {"ic12", 64U},  {"ic07", 128U}, {"ic13", 256U},
      {"ic08", 256U}, {"ic14", 512U}, {"ic09", 512U}, {"ic10", 1024U}};
  check((file.size() > 8U) && (std::memcmp(file.data(), "icns", 4U) == 0) &&
            (big(file, 4U) == file.size()),
        "the .icns names its own length");
  std::size_t next = 8U;
  bool whole = true;
  for (const Picture &picture : kPictures) {
    whole = whole && ((next + 8U) <= file.size()) &&
            (std::memcmp(&file[next], picture.type, 4U) == 0) &&
            png_at(file, next + 8U, picture.side);
    if (!whole) {
      break;
    }
    next += big(file, next + 4U);
  }
  check(whole && (next == file.size()),
        "the .icns holds each size macOS shows, at both densities");
}

void check_png_file() {
  check(png_at(engine::tools::app_icon_png(256, 0.0F), 0U, 256U),
        "the PNG is the icon at the size asked for");
  check(engine::tools::app_icon_png(0, 0.0F).empty() &&
            engine::tools::app_icon_png(-1, 0.0F).empty() &&
            engine::tools::app_icon_png(kMaxAppIconSide + 1, 0.0F).empty(),
        "no PNG is written at a size the icon is not drawn at");
}

} // namespace

/// Runs this executable or test program.
int main() {
  check_shapes();
  check_faces();
  check_small_and_margin();
  check_refusals();
  check_windows_file();
  check_apple_file();
  check_png_file();
  return g_tests.finish("app_icon");
}
