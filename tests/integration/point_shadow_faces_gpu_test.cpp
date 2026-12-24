// Regression for #1670: the shadow a point light casts lies behind what
// casts it, in every direction. The light hangs in the middle of a closed
// room, and in front of each wall stands a small sheet, off centre both
// ways, so its shadow falls away from the middle of the wall. The faces of
// the light's shadow map used to be drawn upside down on a device that fills
// a picture from the top, and every shadow lay mirrored across its wall. A
// caster straight in front of the light hides that, as the one of
// engine_integration_local_light_shadows_gpu does.
//
// The sheets are one-sided and face the light: a map that keeps the sides
// turned away from it instead holds none of them. Both lighting paths read
// the maps, each with its own code, so both are measured.

#include "../gpu_frame_points.h"
#include "../gpu_scene_fixture.h"

#include "engine/math/quat.h"

#include <array>
#include <cstdio>
#include <cstdlib>
#include <initializer_list>

namespace {

using engine::math::Vec3;
using engine::runtime::Entity;
using engine::runtime::kInvalidEntity;
using engine::runtime::World;
using engine::tests::CapturedFrame;

/// Metres from the light to each wall, and to the sheet in front of it.
constexpr float kWall = 3.0F;
constexpr float kSheet = 1.5F;

/// One direction the light shines in: the wall's way from the light, the two
/// ways across it, and the turn that points a plane's front at the light.
struct Side final {
  const char *name;
  Vec3 out;
  Vec3 across;
  Vec3 along;
  Vec3 turnAxis;
  float turn;
};

constexpr float kQuarterTurn = 1.57079632679F;
constexpr Vec3 kX(1.0F, 0.0F, 0.0F);
constexpr Vec3 kY(0.0F, 1.0F, 0.0F);
constexpr Vec3 kZ(0.0F, 0.0F, 1.0F);

constexpr std::array<Side, 6> kSides = {{
    {"+X", kX, kY, kZ, kZ, kQuarterTurn},
    {"-X", Vec3(-1.0F, 0.0F, 0.0F), kY, kZ, kZ, -kQuarterTurn},
    {"+Y", kY, kX, kZ, kX, 2.0F * kQuarterTurn},
    {"-Y", Vec3(0.0F, -1.0F, 0.0F), kX, kZ, kX, 0.0F},
    {"+Z", kZ, kX, kY, kX, -kQuarterTurn},
    {"-Z", Vec3(0.0F, 0.0F, -1.0F), kX, kY, kX, kQuarterTurn},
}};

/// The point `distance` metres out from the light towards `side`, `across`
/// and `along` metres off its middle.
Vec3 place(const Side &side, float distance, float across,
           float along) noexcept {
  return engine::math::add(
      engine::math::mul(side.out, distance),
      engine::math::add(engine::math::mul(side.across, across),
                        engine::math::mul(side.along, along)));
}

/// How far off the middle a sheet hangs, across and along its wall. Its
/// shadow, on the wall twice as far from the light, is twice as far off.
constexpr float kAcross = 0.5F;
constexpr float kAlong = 0.35F;

/// Adds a plane of `size` metres a side at `at`, its front to the light. The
/// built-in one is ten metres wide.
bool add_facing(World &world, const Side &side, const Vec3 &at,
                float size) noexcept {
  engine::runtime::Transform transform{};
  transform.position = at;
  transform.rotation = engine::math::from_axis_angle(side.turnAxis, side.turn);
  transform.scale = Vec3(size / 10.0F, 1.0F, size / 10.0F);
  return engine::tests::add_builtin_mesh(world, "builtin://plane", transform,
                                         Vec3(0.8F, 0.8F, 0.8F)) !=
         kInvalidEntity;
}

/// Builds the room around the light and looks into it from the corner
/// `corner` metres out on every axis, a little past the light, where the
/// picture takes in the three walls opposite; returns the light.
Entity build_room(World &world, float corner) noexcept {
  engine::runtime::reset_world(world);
  for (const Side &side : kSides) {
    if (!add_facing(world, side, place(side, kWall, 0.0F, 0.0F),
                    2.0F * kWall) ||
        !add_facing(world, side, place(side, kSheet, kAcross, kAlong), 0.4F)) {
      return kInvalidEntity;
    }
  }
  engine::runtime::LightComponent sunLight{};
  sunLight.intensity = 0.0F;
  const Entity sun = world.create_scene_object();
  const Entity lamp = world.create_scene_object();
  if ((sun == kInvalidEntity) || !world.add_light_component(sun, sunLight) ||
      !engine::tests::look_from(world, Vec3(corner, corner, corner),
                                Vec3(0.0F, -0.22F * corner, 0.0F))) {
    return kInvalidEntity;
  }
  return lamp;
}

/// Sets whether the lamp casts shadows, and captures the settled frame.
bool capture_lamp(engine::EnginePipeline &pipeline, World &world, Entity lamp,
                  bool cast, const char *path, CapturedFrame *out) noexcept {
  engine::runtime::PointLightComponent light{};
  light.intensity = 6.0F;
  light.radius = 14.0F;
  light.castShadow = cast;
  static_cast<void>(world.remove_point_light_component(lamp));
  return world.add_point_light_component(lamp, light) &&
         engine::tests::settle_frames(pipeline, 10) &&
         engine::tests::capture_presented_frame(pipeline, path, out);
}

/// How many levels darker `shadowed` is than `lit` at the pixel showing
/// `point`, averaged over the channels; false when the frame does not show
/// it.
bool darkening_at(const CapturedFrame &lit, const CapturedFrame &shadowed,
                  const Vec3 &point, int *out) noexcept {
  int x = 0;
  int y = 0;
  if (!engine::tests::pixel_of(lit, point, &x, &y)) {
    return false;
  }
  int drop = 0;
  for (std::uint32_t c = 0U; c < 3U; ++c) {
    drop +=
        static_cast<int>(lit.channel(static_cast<std::uint32_t>(x),
                                     static_cast<std::uint32_t>(y), c)) -
        static_cast<int>(shadowed.channel(static_cast<std::uint32_t>(x),
                                          static_cast<std::uint32_t>(y), c));
  }
  *out = drop / 3;
  return true;
}

/// Checks the shadow on `side`'s wall: there behind its sheet, and at none
/// of the three places the sheet's mirror images would put it. A shadow
/// takes the lamp's whole light, tens of levels; a point no shadow reaches
/// is drawn alike with and without them.
bool check_side(const Side &side, const CapturedFrame &lit,
                const CapturedFrame &shadowed, const char *path) noexcept {
  constexpr int kShadowed = 30;
  constexpr int kUnshadowed = 2;
  bool ok = true;
  for (const float across : {1.0F, -1.0F}) {
    for (const float along : {1.0F, -1.0F}) {
      const bool behind = (across > 0.0F) && (along > 0.0F);
      int drop = 0;
      if (!darkening_at(lit, shadowed,
                        place(side, kWall, across * 2.0F * kAcross,
                              along * 2.0F * kAlong),
                        &drop)) {
        std::fprintf(stderr, "FAIL: the %s wall is out of the picture\n",
                     side.name);
        return false;
      }
      std::printf("%s %s wall, %+.0f across %+.0f along: darker by %d%s\n",
                  path, side.name, static_cast<double>(across),
                  static_cast<double>(along), drop,
                  behind ? " (behind the sheet)" : "");
      if (behind ? (drop < kShadowed) : (std::abs(drop) > kUnshadowed)) {
        std::fprintf(stderr, "FAIL: %s, %s wall: %s\n", path, side.name,
                     behind ? "no shadow behind the sheet"
                            : "a shadow where nothing casts one");
        ok = false;
      }
    }
  }
  return ok;
}

/// The three walls seen from `corner`, `first` the index of the first of
/// them in kSides and the others every second one after it.
int check_corner(engine::EnginePipeline &pipeline, World &world, float corner,
                 std::size_t first, const char *path) noexcept {
  const Entity lamp = build_room(world, corner);
  CapturedFrame lit{};
  CapturedFrame shadowed{};
  if (lamp == kInvalidEntity) {
    return 10;
  }
  if (!capture_lamp(pipeline, world, lamp, false, "point_faces_off.tga",
                    &lit) ||
      !capture_lamp(pipeline, world, lamp, true, "point_faces_on.tga",
                    &shadowed)) {
    return 11;
  }
  bool ok = true;
  for (std::size_t s = first; s < kSides.size(); s += 2U) {
    ok = check_side(kSides[s], lit, shadowed, path) && ok;
  }
  return ok ? 0 : 20;
}

int run(engine::EnginePipeline &pipeline, World &world) noexcept {
  using engine::tests::checked;
  checked(engine::core::cvar_set_string("r_fog_mode", "off"), "r_fog_mode");
  checked(engine::core::cvar_set_bool("r_bloom", false), "r_bloom");
  checked(engine::core::cvar_set_bool("r_ssao", false), "r_ssao");

  CapturedFrame probe{};
  if (!engine::tests::settle_frames(pipeline, 2) ||
      !engine::tests::capture_presented_frame(pipeline, "point_faces_probe.tga",
                                              &probe)) {
    std::printf("SKIPPED: the device returned no back-buffer readback\n");
    return 0;
  }
  constexpr float kCorner = 2.7F;
  int result = 0;
  for (const bool deferred : {true, false}) {
    checked(engine::core::cvar_set_bool("r_deferred", deferred), "r_deferred");
    const char *path = deferred ? "deferred" : "forward";
    // From the corner on the positive side of every axis the three negative
    // walls are in view, and the other way about.
    for (const int seen : {check_corner(pipeline, world, kCorner, 1U, path),
                           check_corner(pipeline, world, -kCorner, 0U, path)}) {
      result = (result == 0) ? seen : result;
    }
  }
  return result;
}

} // namespace

int main() {
  return engine::tests::run_gpu_scene_test("point_shadow_faces_gpu_test", &run);
}
