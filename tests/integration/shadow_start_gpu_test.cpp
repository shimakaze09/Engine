// Regression for #1673: a shadow starts at the foot of what casts it, ends
// where it has to, and nothing shadows itself. A shadow map holds one depth
// for a whole texel, so a surface compared with it as it stands is in its own
// shadow in places, and has to be given some room towards the light. That
// room used to be a fixed share of the map's depth range: a hand's width
// near the camera under the sun, two metres ten metres below a spot light.
// Every shadow started that far from its caster, and a low one had none.
//
// Both halves are measured, since either alone is easy to get right. A board
// stands on a floor with the light behind it, high and low, and its shadow
// has to begin at its foot and be as long as the light's height makes it, and
// fade out evenly, not in steps as wide as the map's texels. Hung close over
// the floor with the light straight above, it has to darken the floor below.
// With the light before it, the board and the floor stay as light as without
// shadows right into the corner between them, and so does a board the light
// only grazes, down to just above its foot. Balls and tilted cubes that nothing
// falls on, one of each in every cascade, lose no light at all. The sun, a
// spot light and a point light each light all five scenes, and both lighting
// paths draw them.

#include "../gpu_frame_points.h"
#include "../gpu_scene_fixture.h"
#include "../lit_ball.h"

#include "engine/math/quat.h"
#include "engine/math/vec3.h"

#include <algorithm>
#include <array>
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <initializer_list>

namespace {

using engine::math::Vec3;
using engine::runtime::Entity;
using engine::runtime::kInvalidEntity;
using engine::runtime::World;
using engine::tests::CapturedFrame;

/// The three kinds of light, the switch of each one's shadows, and how wide a
/// texel of its map is at the board, in metres: the first cascade's for a
/// camera that sees 200 metres far, and the lamps' where they stand farthest.
enum class Kind { Sun, Spot, Point };
struct Light final {
  Kind kind;
  const char *name;
  const char *shadows;
  float texel;
};
constexpr std::array<Light, 3> kLights = {{
    {Kind::Sun, "sun", "r_shadows", 0.0162F},
    {Kind::Spot, "spot light", "r_spot_shadows", 0.0065F},
    {Kind::Point, "point light", "r_point_shadows", 0.0097F},
}};

/// Where a light of a scene stands and the way it shines, and the half angle
/// of a spot light's cone. The sun has only the way.
struct Shine final {
  Vec3 from{};
  Vec3 along{};
  float cone = 0.0F;
};

/// Puts the light into a world, and a dark sun beside a lamp, since a world
/// without a directional light is given one.
bool add_light(World &world, Kind kind, const Shine &shine) noexcept {
  engine::runtime::Transform at{};
  at.position = shine.from;
  const Entity lamp = world.create_scene_object(at);
  if (lamp == kInvalidEntity) {
    return false;
  }
  const Vec3 along = engine::math::normalize(shine.along);
  if (kind == Kind::Sun) {
    engine::runtime::LightComponent sun{};
    sun.direction = along;
    sun.intensity = 3.0F;
    return world.add_light_component(lamp, sun);
  }
  if (!engine::tests::add_dark_sun(world)) {
    return false;
  }
  if (kind == Kind::Spot) {
    engine::runtime::SpotLightComponent spot{};
    spot.direction = along;
    spot.intensity = 3.0F;
    spot.radius = 40.0F;
    spot.innerConeAngle = 0.9F * shine.cone;
    spot.outerConeAngle = shine.cone;
    spot.castShadow = true;
    return world.add_spot_light_component(lamp, spot);
  }
  engine::runtime::PointLightComponent point{};
  point.intensity = 3.0F;
  point.radius = 40.0F;
  point.castShadow = true;
  return world.add_point_light_component(lamp, point);
}

/// The light the pixel of `point` shows, a mean of the three channels;
/// negative when the frame does not show the point.
float light_at(const CapturedFrame &frame, const Vec3 &point) noexcept {
  int x = 0;
  int y = 0;
  if (!engine::tests::pixel_of(frame, point, &x, &y)) {
    return -1.0F;
  }
  const std::array<float, 3> light = engine::tests::radiance_at(frame, x, y);
  return (light[0] + light[1] + light[2]) / 3.0F;
}

/// The most of its light a place may lose to nothing. A texel in which a
/// surface shades itself takes up to a quarter of it; a single level of the
/// picture is worth less than this.
constexpr float kMostChanged = 1.0F / 30.0F;

/// The scene settled without the light's shadows and with them.
struct Pair final {
  CapturedFrame plain{};
  CapturedFrame shadowed{};
};

bool capture_pair(engine::EnginePipeline &pipeline, const char *shadows,
                  Pair *out) noexcept {
  using engine::tests::capture_presented_frame;
  using engine::tests::checked;
  using engine::tests::settle_frames;
  checked(engine::core::cvar_set_bool(shadows, false), shadows);
  bool ok =
      settle_frames(pipeline, 8) &&
      capture_presented_frame(pipeline, "shadow_start_off.tga", &out->plain);
  checked(engine::core::cvar_set_bool(shadows, true), shadows);
  ok = ok && settle_frames(pipeline, 8) &&
       capture_presented_frame(pipeline, "shadow_start_on.tga", &out->shadowed);
  return ok;
}

// ---- the board and the floor

/// The board stands on the floor across the way the light comes, the face the
/// camera sees at z = 0, or hangs level over the floor as a shelf does, its
/// near edge there. The gap below the shelf leaves a floor that is looked up
/// the farthest towards its light, the spot light's, a centimetre to spare.
constexpr float kBoardHeight = 0.3F;
constexpr float kBoardThick = 0.03F;
constexpr float kShelfGap = 0.06F;

/// Where the light comes from: behind the board, high or low, so that its
/// shadow falls towards the camera; before it, on the face the camera sees;
/// or straight from above, on the shelf.
enum class Side { Behind, LowBehind, Before, Above };
const char *height_of(Side side) noexcept {
  return (side == Side::LowBehind) ? "low" : "high";
}

/// At 45 degrees from behind and before, 24 from low behind, the lamps a few
/// metres away. Before the board and above the shelf the spot light points
/// elsewhere and lights them with the rim of a wide cone: its map measures
/// depths along the cone's axis, far from the way the light comes there. The
/// tilt lays the map's rows across the board, so that its foot meets the
/// texels in every way. The point light hangs to the side, so that three faces
/// of its cube map meet where the board's shadow ends, and on the board it
/// grazes.
Shine board_shine(Kind kind, Side side) noexcept {
  if ((kind == Kind::Spot) && (side == Side::Before)) {
    return {Vec3(0.0F, 3.5F, 7.0F), Vec3(0.13F, -1.0F, -0.13F), 1.3F};
  }
  if ((kind == Kind::Spot) && (side == Side::Above)) {
    return {Vec3(0.0F, 7.0F, 0.0F), Vec3(1.5F, -1.0F, 0.2F), 1.3F};
  }
  if ((kind == Kind::Point) && (side == Side::Behind)) {
    return {Vec3(-3.69F, 3.801F, -3.5F), Vec3(1.0F, -1.0F, 1.0F), 0.0F};
  }
  if ((kind == Kind::Point) && (side == Side::Before)) {
    return {Vec3(-1.4F, 2.55F, 2.4F), Vec3(1.0F, -1.0F, -1.0F), 0.0F};
  }
  const float away = (kind == Kind::Spot) ? 7.0F : 3.5F;
  const float up = (side == Side::LowBehind) ? 0.45F : 1.0F;
  const float before =
      (side == Side::Above) ? 0.0F : ((side == Side::Before) ? 1.0F : -1.0F);
  const Vec3 from(0.0F, up * away, before * away);
  return {from, engine::math::mul(from, -1.0F), 0.3F};
}

/// Where a shadow ends on the floor, in metres from the board's foot, and how
/// far to either side of that the picture may show it: half a texel of the
/// map, which the slanting light stretches over the floor.
struct ShadowEnd final {
  float at = 0.0F;
  float slack = 0.0F;
};

/// The end of the board's shadow with the light behind it: where the light
/// over the board's top edge meets the floor.
ShadowEnd board_shadow_end(const Light &light, Side side) noexcept {
  const Vec3 from = board_shine(light.kind, side).from;
  const float drop =
      (light.kind == Kind::Sun) ? from.y : (from.y - kBoardHeight);
  const float slope = drop / -from.z;
  const float steepness = slope / std::sqrt(1.0F + (slope * slope));
  return {kBoardHeight / slope, 0.5F * light.texel / steepness};
}

/// Where a second board has its foot while the light shines from before the
/// first, and how it is turned: until the light only grazes the face the
/// camera sees.
constexpr Vec3 kTurnedFoot(1.0F, 0.0F, 0.0F);
engine::math::Quat board_turn(Kind kind) noexcept {
  return engine::math::from_axis_angle(Vec3(0.0F, 1.0F, 0.0F),
                                       (kind == Kind::Point) ? 0.46F : -1.3F);
}

/// The place `across` and `up` metres along that face from the middle of its
/// lower edge.
Vec3 turned_place(Kind kind, float across, float up) noexcept {
  return engine::math::add(
      kTurnedFoot, engine::math::rotate_vector(
                       Vec3(across, up, 0.5F * kBoardThick), board_turn(kind)));
}

constexpr float kTurnedWidth = 0.3F;
bool add_turned_board(World &world, Kind kind, const Vec3 &colour) noexcept {
  engine::runtime::Transform board{};
  board.position =
      engine::math::add(kTurnedFoot, Vec3(0.0F, 0.5F * kBoardHeight, 0.0F));
  board.rotation = board_turn(kind);
  board.scale = Vec3(kTurnedWidth, kBoardHeight, kBoardThick);
  return engine::tests::add_builtin_mesh(world, "builtin://cube", board,
                                         colour) != kInvalidEntity;
}

bool build_board(World &world, Kind kind, Side side) noexcept {
  engine::runtime::reset_world(world);
  engine::runtime::Transform board{};
  board.position = Vec3(0.0F, 0.5F * kBoardHeight, -0.5F * kBoardThick);
  board.scale = Vec3(1.0F, kBoardHeight, kBoardThick);
  if (side == Side::Above) {
    board.position =
        Vec3(0.0F, kShelfGap + (0.5F * kBoardThick), -0.5F * kBoardHeight);
    board.scale = Vec3(1.0F, kBoardThick, kBoardHeight);
  }
  const Vec3 grey(0.8F, 0.8F, 0.8F);
  return (engine::tests::add_builtin_mesh(world, "builtin://plane", {}, grey) !=
          kInvalidEntity) &&
         (engine::tests::add_builtin_mesh(world, "builtin://cube", board,
                                          grey) != kInvalidEntity) &&
         ((side != Side::Before) || add_turned_board(world, kind, grey)) &&
         add_light(world, kind, board_shine(kind, side)) &&
         engine::tests::look_from(world, Vec3(0.0F, 1.2F, 1.4F),
                                  Vec3(0.0F, 0.0F, 0.15F));
}

/// The share of its light the shadows take from a place: 1, as from a dark
/// one, when the picture does not show it.
float light_gone(const Pair &pair, const Vec3 &point) noexcept {
  const float plain = light_at(pair.plain, point);
  return (plain > 0.0F) ? (1.0F - (light_at(pair.shadowed, point) / plain))
                        : 1.0F;
}

/// The most light that goes or comes from one place to the next on the way
/// over the floor between two points, 2.5 mm at a time: a pixel or two.
float most_at_once(const Pair &pair, const Vec3 &from,
                   const Vec3 &to) noexcept {
  const Vec3 way = engine::math::sub(to, from);
  const int steps = static_cast<int>(engine::math::length(way) / 0.0025F);
  float most = 0.0F;
  float before = light_gone(pair, from);
  for (int step = 1; step <= steps; ++step) {
    const float share = static_cast<float>(step) / static_cast<float>(steps);
    const float here = light_gone(
        pair, engine::math::add(from, engine::math::mul(way, share)));
    most = std::max(most, std::fabs(here - before));
    before = here;
  }
  return most;
}

/// Whether the board's shadow fades out evenly, over its end and over its
/// side. Two of the finest texels here are a centimetre, of which a pixel
/// shows a quarter; texels that count whole bring a third of the light at
/// once.
bool edges_fade(const Pair &pair, const Light &light, Side side,
                const char *path) noexcept {
  constexpr float kMostAtOnce = 0.27F;
  const float end = board_shadow_end(light, side).at;
  const Vec3 middle(0.1F, 0.0F, 0.5F * end);
  const float over_end =
      most_at_once(pair, middle, Vec3(0.1F, 0.0F, end + 0.1F));
  const float over_side =
      most_at_once(pair, middle, Vec3(0.9F, 0.0F, 0.5F * end));
  std::printf("%s, %s %s: at most %.1f%% of the light comes at once at the "
              "shadow's end, %.1f%% at its side\n",
              path, height_of(side), light.name,
              static_cast<double>(100.0F * over_end),
              static_cast<double>(100.0F * over_side));
  if ((over_end <= kMostAtOnce) && (over_side <= kMostAtOnce)) {
    return true;
  }
  std::fprintf(stderr, "FAIL: %s, %s %s: the shadow ends in steps\n", path,
               height_of(side), light.name);
  return false;
}

/// Whether the board's shadow runs unbroken from the board's foot to where it
/// has to end. The filter softens a shadow's end as far to one side as to the
/// other, so the shares of light gone from the middle of the shadow on add up
/// to the way from there to the end. In full shadow the floor keeps the
/// constant ambient light, up to 8% of the whole under a low light. At the
/// foot the filter also reads the lit floor behind the board: the shadow has
/// begun where it is half as dark as in its middle.
bool shadow_fits(const Pair &pair, const Light &light, Side side,
                 const char *path) noexcept {
  constexpr float kStep = 0.0025F;
  constexpr float kMostLate = 0.01F;
  constexpr float kLeastDark = 0.9F;
  constexpr float kBegun = 0.5F;
  const ShadowEnd wanted = board_shadow_end(light, side);
  const auto gone = [&pair](int step) noexcept {
    return light_gone(pair, Vec3(0.1F, 0.0F, static_cast<float>(step) * kStep));
  };
  const int middle = static_cast<int>(0.5F * wanted.at / kStep);
  const int last = static_cast<int>((wanted.at + 0.1F) / kStep);
  const float dark = gone(middle);
  int first = middle;
  while ((first > 1) && (gone(first - 1) >= (kBegun * dark))) {
    --first;
  }
  float steps = static_cast<float>(middle) + 0.5F;
  for (int step = middle + 1; step <= last; ++step) {
    steps += gone(step) / std::max(dark, kLeastDark);
  }
  const float start = static_cast<float>(first) * kStep;
  const float end = steps * kStep;
  std::printf("%s, %s %s: the shadow takes %.1f%% of the light and runs from "
              "%.4f to %.4f m, and should end at %.4f, give or take %.4f\n",
              path, height_of(side), light.name,
              static_cast<double>(100.0F * dark), static_cast<double>(start),
              static_cast<double>(end), static_cast<double>(wanted.at),
              static_cast<double>(wanted.slack + kStep));
  if ((dark >= kLeastDark) && (start <= kMostLate) &&
      (std::fabs(end - wanted.at) <= (wanted.slack + kStep))) {
    return true;
  }
  std::fprintf(stderr, "FAIL: %s, %s %s: the board's shadow does not fit it\n",
               path, height_of(side), light.name);
  return false;
}

/// The most light gone from the board and the floor before it, up to 2 cm from
/// the line they meet in. Each slants away from the light on the other's side
/// of that line, where the filter reads both.
float gone_at_foot(const Pair &pair) noexcept {
  float most = 0.0F;
  for (int i = 1; i <= 8; ++i) {
    const float off = 0.0025F * static_cast<float>(i);
    for (int j = -5; j <= 5; ++j) {
      const float across = 0.02F * static_cast<float>(j);
      most = std::max({most, light_gone(pair, Vec3(across, off, 0.0F)),
                       light_gone(pair, Vec3(across, 0.0F, off))});
    }
  }
  return most;
}

/// The most light gone from the turned board, from 7.5 mm up. The light comes
/// to it from the side, which asks for a longer step at its very foot than a
/// surface is given.
float gone_where_grazed(const Pair &pair, Kind kind) noexcept {
  constexpr float kStep = 0.005F;
  constexpr float kLowest = 0.0075F;
  constexpr float kInside = 0.015F;
  constexpr int kRows =
      static_cast<int>((kBoardHeight - kInside - kLowest) / kStep);
  constexpr int kColumns =
      static_cast<int>(((0.5F * kTurnedWidth) - kInside) / kStep);
  float most = 0.0F;
  for (int row = 0; row <= kRows; ++row) {
    const float up = kLowest + (kStep * static_cast<float>(row));
    for (int column = -kColumns; column <= kColumns; ++column) {
      const float across = kStep * static_cast<float>(column);
      most = std::max(most, light_gone(pair, turned_place(kind, across, up)));
    }
  }
  return most;
}

/// Whether the lit boards and the floor are as light with the light's shadows
/// as without.
bool lit_boards_stay_lit(const Pair &pair, const Light &light,
                         const char *path) noexcept {
  const float facing = gone_at_foot(pair);
  const float grazed = gone_where_grazed(pair, light.kind);
  std::printf("%s, %s: at most %.1f%% of the light gone at the lit foot, "
              "%.1f%% from the grazed board\n",
              path, light.name, static_cast<double>(100.0F * facing),
              static_cast<double>(100.0F * grazed));
  if ((facing <= kMostChanged) && (grazed <= kMostChanged)) {
    return true;
  }
  std::fprintf(stderr, "FAIL: %s, %s: %s is shaded by itself\n", path,
               light.name,
               (facing <= kMostChanged) ? "the grazed board" : "the lit foot");
  return false;
}

/// Whether the floor under the shelf is dark, far enough in that the filter
/// reads nothing beside the shelf. A floor that faces the light is looked up
/// the farthest towards it, and must not be looked up past the shelf. In full
/// shadow it keeps the constant ambient light, 3% of the whole here; one tap
/// that sees the light adds a twentieth at the least.
bool shelf_shades_floor(const Pair &pair, const Light &light,
                        const char *path) noexcept {
  constexpr float kMostLeft = 0.05F;
  const Vec3 point(0.1F, 0.0F, -0.05F);
  const float plain = light_at(pair.plain, point);
  if (plain <= 0.0F) {
    std::fprintf(stderr, "FAIL: the floor under the shelf is out of sight\n");
    return false;
  }
  const float left = light_at(pair.shadowed, point) / plain;
  std::printf("%s, %s: %.1f%% of the light left under the shelf\n", path,
              light.name, static_cast<double>(100.0F * left));
  if (left <= kMostLeft) {
    return true;
  }
  std::fprintf(stderr, "FAIL: %s, %s: the floor under the shelf is lit\n", path,
               light.name);
  return false;
}

// ---- the balls and cubes nothing shades

/// Where the camera of this scene stands, looking along -z.
constexpr Vec3 kEye(0.0F, 0.0F, 0.0F);

/// One column of the picture: a ball over a cube, both `distance` metres off
/// and `across` times that to the side. Every size grows with the distance,
/// so that each column looks alike. The nearer ones stand on the side the
/// light carries their shadows to, so that none falls on another. Places the
/// light meets at a cosine below `leastLit` are left out.
struct Column final {
  float distance;
  float across;
  float leastLit = 0.1F;
};
constexpr float kUp = 0.28F;
constexpr float kBallSize = 0.17F;
constexpr float kCubeSize = 0.24F;

/// The sun's columns stand one in each cascade of a camera that sees 200
/// metres far, the lamps' within a dozen metres. In the farthest cascade the
/// depth buffer's steps, close to a centimetre, tilt the faces the deferred
/// path finds in it by up to 4 degrees. That marks single places the light
/// only grazes, on some devices and not on others.
std::array<Column, 4> columns_of(Kind kind) noexcept {
  if (kind == Kind::Sun) {
    return {{{6.0F, 0.75F},
             {20.0F, 0.25F},
             {45.0F, -0.25F},
             {120.0F, -0.75F, 0.3F}}};
  }
  return {{{5.0F, 0.75F}, {7.0F, 0.25F}, {9.0F, -0.25F}, {12.0F, -0.75F}}};
}

/// The sun shines from the camera's upper left, and the lamps hang there.
Shine objects_shine(Kind kind) noexcept {
  if (kind == Kind::Sun) {
    return {Vec3{}, Vec3(1.2F, -0.9F, -1.0F), 0.0F};
  }
  return {Vec3(-2.0F, 1.5F, 0.0F), Vec3(0.28F, -0.2F, -1.0F), 1.0F};
}

Vec3 ball_centre(const Column &column) noexcept {
  return engine::math::mul(Vec3(column.across, kUp, -1.0F), column.distance);
}

Vec3 cube_centre(const Column &column) noexcept {
  return engine::math::mul(Vec3(column.across, -kUp, -1.0F), column.distance);
}

/// A turn that shows the camera three faces of a cube, each at another slant
/// to the light.
engine::math::Quat cube_turn() noexcept {
  return engine::math::from_axis_angle(
      engine::math::normalize(Vec3(1.0F, 2.0F, 0.5F)), 0.65F);
}

bool build_objects(World &world, Kind kind) noexcept {
  engine::runtime::reset_world(world);
  const Vec3 grey(0.8F, 0.8F, 0.8F);
  bool ok = add_light(world, kind, objects_shine(kind)) &&
            engine::tests::look_from(world, kEye, Vec3(0.0F, 0.0F, -1.0F));
  for (const Column &column : columns_of(kind)) {
    const Vec3 unit(1.0F, 1.0F, 1.0F);
    engine::runtime::Transform ball{};
    ball.position = ball_centre(column);
    ball.scale = engine::math::mul(unit, 2.0F * kBallSize * column.distance);
    engine::runtime::Transform cube{};
    cube.position = cube_centre(column);
    cube.rotation = cube_turn();
    cube.scale = engine::math::mul(unit, kCubeSize * column.distance);
    ok = ok &&
         (engine::tests::add_builtin_mesh(world, "builtin://sphere", ball,
                                          grey) != kInvalidEntity) &&
         (engine::tests::add_builtin_mesh(world, "builtin://cube", cube,
                                          grey) != kInvalidEntity);
  }
  return ok;
}

/// The places of one object that were compared, and the worst of them.
struct Compared final {
  int places = 0;
  float worst = 0.0F; // the share of the light the shadows changed there
  float slant = 0.0F; // the cosine to the light there
};

/// Compares a place of a surface in `column` that faces `normal`, when the
/// camera sees it and enough of the light falls there.
void compare(const Pair &pair, Kind kind, const Column &column,
             const Vec3 &point, const Vec3 &normal, Compared *out) noexcept {
  constexpr float kLeastFacing = 0.25F;
  const Shine shine = objects_shine(kind);
  const Vec3 toLight = engine::math::normalize(
      (kind == Kind::Sun) ? engine::math::mul(shine.along, -1.0F)
                          : engine::math::sub(shine.from, point));
  const Vec3 toEye = engine::math::normalize(engine::math::sub(kEye, point));
  const float lit = engine::math::dot(normal, toLight);
  if ((lit < column.leastLit) ||
      (engine::math::dot(normal, toEye) < kLeastFacing)) {
    return;
  }
  const float plain = light_at(pair.plain, point);
  if (plain <= 0.0F) {
    return;
  }
  ++out->places;
  const float changed =
      std::fabs(1.0F - (light_at(pair.shadowed, point) / plain));
  if (changed > out->worst) {
    out->worst = changed;
    out->slant = lit;
  }
}

Compared compare_ball(const Pair &pair, Kind kind,
                      const Column &column) noexcept {
  constexpr int kRows = 60;
  constexpr float kPi = 3.14159265F;
  Compared result{};
  for (int row = 1; row < kRows; ++row) {
    for (int turn = 0; turn < (2 * kRows); ++turn) {
      const float down = kPi * static_cast<float>(row) / kRows;
      const float around = kPi * static_cast<float>(turn) / kRows;
      const Vec3 normal(std::sin(down) * std::cos(around), std::cos(down),
                        std::sin(down) * std::sin(around));
      compare(pair, kind, column,
              engine::math::add(
                  ball_centre(column),
                  engine::math::mul(normal, kBallSize * column.distance)),
              normal, &result);
    }
  }
  return result;
}

Compared compare_cube(const Pair &pair, Kind kind,
                      const Column &column) noexcept {
  constexpr int kAcross = 24;
  constexpr float kReach = 0.46F; // of the side: up to just inside its edges
  Compared result{};
  for (int face = 0; face < 6; ++face) {
    const float sign = ((face % 2) == 0) ? 1.0F : -1.0F;
    std::array<float, 3> out{};
    out[static_cast<std::size_t>(face / 2)] = sign;
    const Vec3 normal =
        engine::math::rotate_vector(Vec3(out[0], out[1], out[2]), cube_turn());
    for (int i = 0; i <= kAcross; ++i) {
      for (int j = 0; j <= kAcross; ++j) {
        std::array<float, 3> at{};
        at[static_cast<std::size_t>(face / 2)] = 0.5F * sign;
        at[static_cast<std::size_t>(((face / 2) + 1) % 3)] =
            kReach * ((2.0F * static_cast<float>(i) / kAcross) - 1.0F);
        at[static_cast<std::size_t>(((face / 2) + 2) % 3)] =
            kReach * ((2.0F * static_cast<float>(j) / kAcross) - 1.0F);
        const Vec3 offset = engine::math::mul(
            engine::math::rotate_vector(Vec3(at[0], at[1], at[2]), cube_turn()),
            kCubeSize * column.distance);
        compare(pair, kind, column,
                engine::math::add(cube_centre(column), offset), normal,
                &result);
      }
    }
  }
  return result;
}

/// Whether every ball and cube is as light with the light's shadows as
/// without.
bool nothing_shades_itself(const Pair &pair, const Light &light,
                           const char *path) noexcept {
  constexpr int kLeastPlaces = 200;
  bool ok = true;
  for (const Column &column : columns_of(light.kind)) {
    for (const bool round : {true, false}) {
      const Compared result = round ? compare_ball(pair, light.kind, column)
                                    : compare_cube(pair, light.kind, column);
      const char *what = round ? "ball" : "cube";
      std::printf("%s, %s, %s %.0f m away: %d places, at most %.1f%% of the "
                  "light gone (cosine to the light %.2f)\n",
                  path, light.name, what, static_cast<double>(column.distance),
                  result.places, static_cast<double>(100.0F * result.worst),
                  static_cast<double>(result.slant));
      if ((result.places < kLeastPlaces) || (result.worst > kMostChanged)) {
        std::fprintf(stderr, "FAIL: %s, %s: the %s %.0f m away shades itself\n",
                     path, light.name, what,
                     static_cast<double>(column.distance));
        ok = false;
      }
    }
  }
  return ok;
}

/// One scene under one light on one path: 0 when `holds` says so, 20 when it
/// does not, 10 and 11 when the scene or a frame did not come about.
template <typename Build, typename Holds>
int check_scene(engine::EnginePipeline &pipeline, const Light &light,
                const char *path, Build &&build, Holds &&holds) noexcept {
  Pair pair{};
  if (!build()) {
    return 10;
  }
  if (!capture_pair(pipeline, light.shadows, &pair)) {
    return 11;
  }
  return holds(pair, light, path) ? 0 : 20;
}

/// The five scenes under one light on one path; the first result that is
/// not 0.
int check_light(engine::EnginePipeline &pipeline, World &world,
                const Light &light, const char *path) noexcept {
  const auto board = [&world, &light](Side side) noexcept {
    return [&world, &light, side]() noexcept {
      return build_board(world, light.kind, side);
    };
  };
  const auto fits = [](Side side) noexcept {
    return [side](const Pair &pair, const Light &from,
                  const char *drawn) noexcept {
      const bool fit = shadow_fits(pair, from, side, drawn);
      return edges_fade(pair, from, side, drawn) && fit;
    };
  };
  const std::array<int, 5> results = {
      check_scene(pipeline, light, path, board(Side::Behind),
                  fits(Side::Behind)),
      check_scene(pipeline, light, path, board(Side::LowBehind),
                  fits(Side::LowBehind)),
      check_scene(pipeline, light, path, board(Side::Before),
                  lit_boards_stay_lit),
      check_scene(pipeline, light, path, board(Side::Above),
                  shelf_shades_floor),
      check_scene(
          pipeline, light, path,
          [&]() noexcept { return build_objects(world, light.kind); },
          nothing_shades_itself)};
  for (const int result : results) {
    if (result != 0) {
      return result;
    }
  }
  return 0;
}

int run(engine::EnginePipeline &pipeline, World &world) noexcept {
  engine::tests::show_plain_light();
  CapturedFrame probe{};
  if (!engine::tests::settle_frames(pipeline, 2) ||
      !engine::tests::capture_presented_frame(
          pipeline, "shadow_start_probe.tga", &probe)) {
    std::printf("SKIPPED: the device returned no back-buffer readback\n");
    return 0;
  }
  int result = 0;
  for (const bool deferred : {true, false}) {
    engine::tests::checked(engine::core::cvar_set_bool("r_deferred", deferred),
                           "r_deferred");
    for (const Light &light : kLights) {
      const int seen = check_light(pipeline, world, light,
                                   deferred ? "deferred" : "forward");
      result = (result == 0) ? seen : result;
    }
  }
  return result;
}

} // namespace

int main() {
  return engine::tests::run_gpu_scene_test("shadow_start_gpu_test", &run);
}
