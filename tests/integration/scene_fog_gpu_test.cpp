// Verifies on a real render device that a scene's fog is its own (#1201):
// a floor running to the horizon, seen level from two metres up, renders
// with no fog when the scene has no Fog component, whatever the fog cvars
// hold, and with its Fog when it has one, the far floor taking the fog's
// colour. r_fog_source "off" leaves out the scene's Fog, and "cvars" draws
// the cvars' fog over a scene that has none.
//
// The fog is magenta, so the far floor's share of it reads as red and blue
// above green: (R + B) / 2 - G, in 8-bit levels.

#include "../gpu_scene_fixture.h"

#include "engine/core/cvar.h"

#include <cstdio>

namespace {

using engine::runtime::Entity;
using engine::runtime::kInvalidEntity;
using engine::runtime::World;
using engine::tests::CapturedFrame;

/// The floor just below the horizon, far from the camera, and the floor
/// at the bottom of the frame, a few metres away; fractions of the frame.
struct Region final {
  double x0, y0, x1, y1;
};
constexpr Region kFarFloor{0.3, 0.52, 0.7, 0.56};
constexpr Region kNearFloor{0.3, 0.9, 0.7, 1.0};

/// A dense magenta fog: at the far floor's hundred-odd metres it hides the
/// floor almost whole, at the near floor's few metres it barely shows.
engine::runtime::FogComponent magenta_fog() noexcept {
  engine::runtime::FogComponent fog{};
  fog.distanceMode = 3U;
  fog.distanceDensity = 0.05F;
  fog.color = engine::math::Vec3(1.0F, 0.0F, 1.0F);
  return fog;
}

/// The floor, a sun and the camera; and a Fog entity when `withFog`.
bool author_scene(World &world, bool withFog) noexcept {
  const Entity sun = world.create_scene_object();
  engine::runtime::LightComponent light{};
  light.direction = engine::math::Vec3(0.3F, -0.8F, -0.5F);
  light.intensity = 2.0F;
  if ((engine::tests::add_builtin_mesh(
           world, "builtin://plane",
           engine::tests::framed_floor_transform(400.0F),
           engine::math::Vec3(0.4F, 0.6F, 0.4F)) == kInvalidEntity) ||
      (sun == kInvalidEntity) || !world.add_light_component(sun, light) ||
      !engine::tests::look_from(world, engine::math::Vec3(0.0F, 2.0F, 0.0F),
                                engine::math::Vec3(0.0F, 2.0F, -10.0F))) {
    return false;
  }
  if (!withFog) {
    return true;
  }
  const Entity fog = world.create_entity();
  return (fog != kInvalidEntity) && world.add_fog(fog, magenta_fog());
}

/// The region's magenta: mean (R + B) / 2 - G over it.
double magenta(const CapturedFrame &frame, const Region &region) noexcept {
  const auto w = static_cast<double>(frame.width);
  const auto h = static_cast<double>(frame.height);
  const auto x0 = static_cast<std::uint32_t>(region.x0 * w);
  const auto y0 = static_cast<std::uint32_t>(region.y0 * h);
  const auto x1 = static_cast<std::uint32_t>(region.x1 * w);
  const auto y1 = static_cast<std::uint32_t>(region.y1 * h);
  const double blue = engine::tests::mean_channel(frame, 0U, x0, y0, x1, y1);
  const double green = engine::tests::mean_channel(frame, 1U, x0, y0, x1, y1);
  const double red = engine::tests::mean_channel(frame, 2U, x0, y0, x1, y1);
  return ((red + blue) * 0.5) - green;
}

/// Renders the World as it stands and reads the far and near floor.
bool capture(engine::EnginePipeline &pipeline, const char *path, double *far,
             double *near) noexcept {
  CapturedFrame frame{};
  if (!engine::tests::settle_frames(pipeline, 8) ||
      !engine::tests::capture_presented_frame(pipeline, path, &frame)) {
    return false;
  }
  *far = magenta(frame, kFarFloor);
  *near = magenta(frame, kNearFloor);
  return true;
}

// The green floor reads well under zero on this measure, about -50 levels,
// and a fogged far floor well over it; 40 levels above the unfogged reading
// separates the two with room for any rasterizer's filtering.
constexpr double kFogged = 40.0;

int run(engine::EnginePipeline &pipeline, World &world) noexcept {
  using engine::tests::checked;
  // The fog cvars hold a fog the scene does not have; under the default
  // source they must not draw.
  checked(engine::core::cvar_set_string("r_fog_mode", "exp2"), "r_fog_mode");
  checked(engine::core::cvar_set_float("r_fog_density", 0.05F),
          "r_fog_density");
  checked(engine::core::cvar_set_string("r_fog_color", "1 0 1"),
          "r_fog_color");
  checked(engine::core::cvar_set_bool("r_bloom", false), "r_bloom");

  double clearFar = 0.0;
  double clearNear = 0.0;
  if (!author_scene(world, false) ||
      !capture(pipeline, "scene_fog_none.tga", &clearFar, &clearNear)) {
    std::printf("SKIPPED: the device returned no back-buffer readback\n");
    return 0;
  }
  engine::runtime::reset_world(world);
  double foggedFar = 0.0;
  double foggedNear = 0.0;
  if (!author_scene(world, true) ||
      !capture(pipeline, "scene_fog_magenta.tga", &foggedFar, &foggedNear)) {
    return 1;
  }
  checked(engine::core::cvar_set_string("r_fog_source", "off"),
          "r_fog_source");
  double offFar = 0.0;
  double offNear = 0.0;
  if (!capture(pipeline, "scene_fog_off.tga", &offFar, &offNear)) {
    return 2;
  }
  engine::runtime::reset_world(world);
  checked(engine::core::cvar_set_string("r_fog_source", "cvars"),
          "r_fog_source");
  double cvarFar = 0.0;
  double cvarNear = 0.0;
  if (!author_scene(world, false) ||
      !capture(pipeline, "scene_fog_cvars.tga", &cvarFar, &cvarNear)) {
    return 3;
  }
  checked(engine::core::cvar_set_string("r_fog_source", "scene"),
          "r_fog_source");
  std::printf("scene_fog_gpu_test: far/near magenta: none %.1f/%.1f, scene "
              "Fog %.1f/%.1f, source off %.1f/%.1f, source cvars %.1f/%.1f\n",
              clearFar, clearNear, foggedFar, foggedNear, offFar, offNear,
              cvarFar, cvarNear);
  int result = 0;
  if (foggedFar < clearFar + kFogged) {
    std::fprintf(stderr, "FAIL: the scene's Fog does not fog the far floor\n");
    result = 10;
  }
  // Two renders of one unfogged floor: only readback rounding apart.
  if ((offFar > clearFar + 1.0) || (offFar < clearFar - 1.0)) {
    std::fprintf(stderr, "FAIL: r_fog_source off still draws the Fog\n");
    result = 11;
  }
  if (cvarFar < clearFar + kFogged) {
    std::fprintf(stderr, "FAIL: r_fog_source cvars does not draw the cvars' "
                         "fog\n");
    result = 12;
  }
  if (foggedNear > foggedFar - kFogged) {
    std::fprintf(stderr, "FAIL: the fog is no thicker far than near\n");
    result = 13;
  }
  return result;
}

} // namespace

int main() {
  return engine::tests::run_gpu_scene_test("scene_fog_gpu_test", &run);
}
