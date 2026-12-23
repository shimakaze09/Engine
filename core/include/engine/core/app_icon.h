// The engine's icon as shapes: an E folded into a hexagon, so it reads as
// a letter, a nut and a cube at once, cut into flat facets on a rounded
// tile. This is the icon's one definition: the editor draws it from these
// shapes in its own windows, tools/app_icon writes it into the files the
// executables carry, and the platform layer gives it to a window where
// windows carry their own (Linux), so every place shows the same icon at
// its own size.
//
// Names no ImGui, SDL or renderer type and allocates nothing.

#pragma once

#include <cstddef>
#include <cstdint>

namespace engine::core {

/// A point of the icon's unit square: (0, 0) its top left, y down.
struct AppIconPoint final {
  float x = 0.0F;
  float y = 0.0F;
};

/// One flat face of the E: convex, its points clockwise as seen.
struct AppIconFacet final {
  /// The most points a face has, for a painter that copies them.
  static constexpr int kMaxPoints = 5;

  AppIconPoint points[kMaxPoints] = {};
  int pointCount = 0;
  /// How far the tile's colour is taken to white under it, 1 being white.
  /// The faces step down as they turn from the light.
  float white = 1.0F;
};

namespace app_icon {

/// The tile's corner radius against its side, the proportion phones and
/// desktops round their own icons with.
inline constexpr float kCornerRadius = 0.225F;
/// The tile's colours, 0xRRGGBB: `kTileLight` at the top left, mixed to
/// `kTileDark` along kGradientX, kGradientY.
inline constexpr std::uint32_t kTileLight = 0x8A86FFU;
inline constexpr std::uint32_t kTileDark = 0x3A34C2U;
inline constexpr float kGradientX = 0.35F;
inline constexpr float kGradientY = 0.65F;

inline constexpr float kCos30 = 0.8660254F;
inline constexpr float kTan60 = 1.7320508F;

/// The hexagon, pointing up. Its upright side starts three sixteenths in
/// and its stroke is two sixteenths, so at 16 pixels, and every multiple
/// of it, the upright and the middle arm cover whole pixels and stay sharp.
inline constexpr float kRadius = 0.365F;
inline constexpr float kStroke = 0.125F;
inline constexpr float kUprightLeft = 0.1875F;
inline constexpr float kCentreX = kUprightLeft + (kRadius * kCos30);
inline constexpr float kCentreY = 0.5F;
/// The inner hexagon's radius: its edges run kStroke inside the outer's.
inline constexpr float kInnerRadius = kRadius - (kStroke / kCos30);
/// Where the middle arm's point ends.
inline constexpr float kArmEnd = 0.67F;

/// A corner of the hexagon of `radius`, numbered clockwise from the top.
constexpr AppIconPoint corner(int index, float radius) noexcept {
  constexpr float kX[6] = {0.0F, kCos30, kCos30, 0.0F, -kCos30, -kCos30};
  constexpr float kY[6] = {-1.0F, -0.5F, 0.5F, 1.0F, 0.5F, -0.5F};
  return {kCentreX + (radius * kX[index]), kCentreY + (radius * kY[index])};
}

/// The stroke along the hexagon's side from corner `from` to corner `to`.
constexpr AppIconFacet side(int from, int to, float white) noexcept {
  return {{corner(from, kRadius), corner(to, kRadius), corner(to, kInnerRadius),
           corner(from, kInnerRadius)},
          4,
          white};
}

/// The E's middle arm, ending in a point cut at the hexagon's own angle.
constexpr AppIconFacet arm() noexcept {
  constexpr float kHalf = kStroke * 0.5F;
  constexpr float kLeft = corner(5, kInnerRadius).x;
  constexpr float kShoulder = kArmEnd - (kHalf / kTan60);
  return {{{kLeft, kCentreY - kHalf},
           {kShoulder, kCentreY - kHalf},
           {kArmEnd, kCentreY},
           {kShoulder, kCentreY + kHalf},
           {kLeft, kCentreY + kHalf}},
          5,
          1.0F};
}

} // namespace app_icon

/// The E: five of the hexagon's six sides, the right one left open, and the
/// arm.
inline constexpr AppIconFacet kAppIconFacets[] = {
    app_icon::side(5, 0, 1.0F),  app_icon::side(0, 1, 0.93F),
    app_icon::side(4, 5, 0.87F), app_icon::side(3, 4, 0.81F),
    app_icon::side(2, 3, 0.76F), app_icon::arm(),
};

/// The E's whole outline, clockwise as seen, for a painter that softens
/// each edge as it fills: filled first, it closes the hairlines two
/// facets' soft edges would leave between them.
inline constexpr AppIconPoint kAppIconOutline[] = {
    app_icon::corner(5, app_icon::kRadius),
    app_icon::corner(0, app_icon::kRadius),
    app_icon::corner(1, app_icon::kRadius),
    app_icon::corner(1, app_icon::kInnerRadius),
    app_icon::corner(0, app_icon::kInnerRadius),
    app_icon::corner(5, app_icon::kInnerRadius),
    app_icon::arm().points[0],
    app_icon::arm().points[1],
    app_icon::arm().points[2],
    app_icon::arm().points[3],
    app_icon::arm().points[4],
    app_icon::corner(4, app_icon::kInnerRadius),
    app_icon::corner(3, app_icon::kInnerRadius),
    app_icon::corner(2, app_icon::kInnerRadius),
    app_icon::corner(2, app_icon::kRadius),
    app_icon::corner(3, app_icon::kRadius),
    app_icon::corner(4, app_icon::kRadius),
};

/// The largest icon raster_app_icon draws, the largest a macOS icon file
/// holds.
inline constexpr int kMaxAppIconSide = 1024;

/// Draws the icon `side` pixels square into `rgba`, rows from the top, four
/// bytes a pixel with straight alpha, clear outside the tile. `margin` is
/// left clear around the tile, as a part of the side: 0 fills the square.
/// False, with `rgba` untouched, when the side is out of range, the margin
/// is not in [0, 0.5) or `capacity` bytes do not hold the picture. Any
/// thread; allocates nothing.
bool raster_app_icon(int side, float margin, std::uint8_t *rgba,
                     std::size_t capacity) noexcept;

} // namespace engine::core
