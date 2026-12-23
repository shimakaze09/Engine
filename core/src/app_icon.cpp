// Rasters the engine's icon (engine/core/app_icon.h): a pixel no edge
// crosses takes the colour at its middle, and one an edge does cross is
// sampled on a grid, so the edge shades it by how much of it each shape
// covers.

#include "engine/core/app_icon.h"

#include <algorithm>
#include <cmath>

namespace engine::core {

namespace {

constexpr int kChannels = 4;
/// Samples across a pixel an edge crosses. Small icons take more: at 16
/// pixels a stroke is two pixels wide, and its edges are most of what is
/// seen.
constexpr int kFineSamples = 8;
constexpr int kCoarseSamples = 4;
constexpr int kFineUpTo = 64;

struct Colour final {
  float r = 0.0F;
  float g = 0.0F;
  float b = 0.0F;
};

constexpr Colour colour_of(std::uint32_t rgb) noexcept {
  return {static_cast<float>((rgb >> 16U) & 0xFFU),
          static_cast<float>((rgb >> 8U) & 0xFFU),
          static_cast<float>(rgb & 0xFFU)};
}

Colour mix(const Colour &from, const Colour &to, float amount) noexcept {
  return {from.r + ((to.r - from.r) * amount),
          from.g + ((to.g - from.g) * amount),
          from.b + ((to.b - from.b) * amount)};
}

/// Whether the tile, its edge moved out by `grow`, holds the point. No
/// point is in a tile moved in past its corners' centres.
bool in_tile(AppIconPoint at, float grow) noexcept {
  constexpr float kFar = 1.0F - app_icon::kCornerRadius;
  const float dx = at.x - std::clamp(at.x, app_icon::kCornerRadius, kFar);
  const float dy = at.y - std::clamp(at.y, app_icon::kCornerRadius, kFar);
  const float radius = app_icon::kCornerRadius + grow;
  return (radius > 0.0F) && (((dx * dx) + (dy * dy)) <= (radius * radius));
}

/// Twice the area of the triangle the point makes with the facet's edge
/// `index`: positive inside a clockwise facet, and the edge's length times
/// the point's distance from its line.
float edge_side(const AppIconFacet &facet, int index, AppIconPoint at,
                float *outLengthSquared) noexcept {
  const AppIconPoint &a = facet.points[index];
  const AppIconPoint &b = facet.points[(index + 1) % facet.pointCount];
  const float x = b.x - a.x;
  const float y = b.y - a.y;
  *outLengthSquared = (x * x) + (y * y);
  return (x * (at.y - a.y)) - (y * (at.x - a.x));
}

bool in_facet(const AppIconFacet &facet, AppIconPoint at) noexcept {
  float unused = 0.0F;
  for (int i = 0; i < facet.pointCount; ++i) {
    if (edge_side(facet, i, at, &unused) < 0.0F) {
      return false;
    }
  }
  return true;
}

/// Whether the line of any facet's edge comes within `reach` of the point.
bool near_facet_edge(AppIconPoint at, float reach) noexcept {
  for (const AppIconFacet &facet : kAppIconFacets) {
    for (int i = 0; i < facet.pointCount; ++i) {
      float lengthSquared = 0.0F;
      const float side = edge_side(facet, i, at, &lengthSquared);
      if ((side * side) <= (reach * reach * lengthSquared)) {
        return true;
      }
    }
  }
  return false;
}

/// The icon's colour at a point of its tile.
Colour colour_at(AppIconPoint at) noexcept {
  const float along =
      (at.x * app_icon::kGradientX) + (at.y * app_icon::kGradientY);
  const Colour tile =
      mix(colour_of(app_icon::kTileLight), colour_of(app_icon::kTileDark),
          std::clamp(along, 0.0F, 1.0F));
  for (const AppIconFacet &facet : kAppIconFacets) {
    if (in_facet(facet, at)) {
      return mix(tile, colour_of(0xFFFFFFU), facet.white);
    }
  }
  return tile;
}

std::uint8_t channel(float value) noexcept {
  return static_cast<std::uint8_t>(
      std::lround(std::clamp(value, 0.0F, 255.0F)));
}

void write_pixel(std::uint8_t *pixel, const Colour &colour,
                 float covered) noexcept {
  pixel[0] = channel(colour.r);
  pixel[1] = channel(colour.g);
  pixel[2] = channel(colour.b);
  pixel[3] = channel(255.0F * covered);
}

/// Writes a pixel edges cross, `step` wide around `middle`, from `samples`
/// squared points spread over it.
void sample_pixel(AppIconPoint middle, float step, int samples,
                  std::uint8_t *pixel) noexcept {
  Colour sum{};
  int covered = 0;
  const auto across = static_cast<float>(samples);
  for (int i = 0; i < (samples * samples); ++i) {
    const auto column = static_cast<float>(i % samples);
    const auto row = static_cast<float>(i / samples);
    const AppIconPoint at{middle.x +
                              ((((column + 0.5F) / across) - 0.5F) * step),
                          middle.y + ((((row + 0.5F) / across) - 0.5F) * step)};
    if (in_tile(at, 0.0F)) {
      const Colour colour = colour_at(at);
      sum = {sum.r + colour.r, sum.g + colour.g, sum.b + colour.b};
      ++covered;
    }
  }
  const float share =
      (covered > 0) ? (1.0F / static_cast<float>(covered)) : 0.0F;
  write_pixel(pixel, {sum.r * share, sum.g * share, sum.b * share},
              static_cast<float>(covered) / (across * across));
}

/// Writes the pixel around `middle`, `step` wide, both in the tile's unit
/// square.
void raster_pixel(AppIconPoint middle, float step, int samples,
                  std::uint8_t *pixel) noexcept {
  // Half the pixel's diagonal, a little over: an edge farther from its
  // middle than this does not cross it.
  const float reach = step * 0.71F;
  if (!in_tile(middle, reach)) {
    write_pixel(pixel, Colour{}, 0.0F);
  } else if (!in_tile(middle, -reach) || near_facet_edge(middle, reach)) {
    sample_pixel(middle, step, samples, pixel);
  } else {
    write_pixel(pixel, colour_at(middle), 1.0F);
  }
}

} // namespace

bool raster_app_icon(int side, float margin, std::uint8_t *rgba,
                     std::size_t capacity) noexcept {
  if ((side <= 0) || (side > kMaxAppIconSide) || (rgba == nullptr) ||
      !(margin >= 0.0F) || !(margin < 0.5F)) {
    return false;
  }
  const auto across = static_cast<std::size_t>(side);
  if (capacity < (across * across * kChannels)) {
    return false;
  }
  const int samples = (side <= kFineUpTo) ? kFineSamples : kCoarseSamples;
  // One pixel's width in the tile's unit square, which the margin makes
  // smaller than the picture, and the tile's coordinate at its edge.
  const float tile = 1.0F - (margin * 2.0F);
  const float step = 1.0F / (static_cast<float>(side) * tile);
  const float origin = -(margin / tile);
  for (std::size_t row = 0U; row < across; ++row) {
    for (std::size_t column = 0U; column < across; ++column) {
      const AppIconPoint middle{
          origin + ((static_cast<float>(column) + 0.5F) * step),
          origin + ((static_cast<float>(row) + 0.5F) * step)};
      raster_pixel(middle, step, samples,
                   rgba + (((row * across) + column) * kChannels));
    }
  }
  return true;
}

} // namespace engine::core
