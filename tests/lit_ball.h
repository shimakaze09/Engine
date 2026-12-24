// Balls lit by an environment alone, for the gpu-labelled suites that check
// what light a surface sends back from which side: a ball turns a surface
// every way at once, so one picture of it holds the answer for every
// direction that faces the camera.

#pragma once

#include <algorithm>
#include <array>
#include <cmath>
#include <cstdint>

#include "gpu_frame_points.h"
#include "gpu_scene_fixture.h"

#include "engine/content/asset_identity.h"
#include "engine/math/color_space.h"
#include "engine/math/scalar.h"
#include "engine/math/vec3.h"
#include "engine/runtime/world.h"

namespace engine::tests {

/// The radius of the balls add_ball makes.
inline constexpr float kBallRadius = 1.0F;

/// Makes the picture tell the scene's light and nothing else: a sky that is
/// the environment, so that a probe captures it, no fog, bloom, occlusion or
/// smoothing, and the one tonemap curve with an exact inverse
/// (radiance_at).
inline void show_plain_light() noexcept {
  checked(core::cvar_set_string("r_sky_model", "cubemap"), "r_sky_model");
  checked(core::cvar_set_string("r_fog_mode", "off"), "r_fog_mode");
  checked(core::cvar_set_bool("r_bloom", false), "r_bloom");
  checked(core::cvar_set_bool("r_fxaa", false), "r_fxaa");
  checked(core::cvar_set_bool("r_ssao", false), "r_ssao");
  checked(set_cvar_int("r_tonemap_operator", 0), "r_tonemap_operator");
}

/// Puts a white ball at `at`. False when the world has no room for it.
inline bool add_ball(runtime::World &world, const math::Vec3 &at,
                     float metallic, float roughness) noexcept {
  runtime::Transform transform{};
  transform.position = at;
  transform.scale = math::mul(math::Vec3(1.0F, 1.0F, 1.0F), 2.0F * kBallRadius);
  runtime::MeshComponent mesh{};
  mesh.meshAssetId = content::make_asset_id_from_path("builtin://sphere");
  mesh.albedo = math::Vec3(1.0F, 1.0F, 1.0F);
  mesh.metallic = metallic;
  mesh.roughness = roughness;
  const runtime::Entity ball = world.create_scene_object(transform);
  return (ball != runtime::kInvalidEntity) &&
         world.add_mesh_component(ball, mesh);
}

/// Takes the sun out of a world: its one directional light gives none, and
/// the environment is all that is left. False when the world has no room.
inline bool add_dark_sun(runtime::World &world) noexcept {
  runtime::LightComponent light{};
  light.intensity = 0.0F;
  const runtime::Entity sun = world.create_scene_object();
  return (sun != runtime::kInvalidEntity) &&
         world.add_light_component(sun, light);
}

/// Lights the world with the environment map whose identity is `guid`.
/// False when the guid does not parse or the world has no room.
inline bool add_sky_light(runtime::World &world, const char *guid) noexcept {
  runtime::SkyLightComponent light{};
  const runtime::Entity sky = world.create_scene_object();
  return content::parse_asset_ref(guid, &light.environmentRef) &&
         (sky != runtime::kInvalidEntity) &&
         world.add_sky_light_component(sky, light);
}

/// Puts a reflection probe at the origin that captures the sky alone: no
/// layer's meshes, so that no ball is in another's light. Its box reaches
/// `halfSize` each way, and a camera inside it is lit by the probe. False
/// when the world has no room.
inline bool add_sky_probe(runtime::World &world, float halfSize) noexcept {
  runtime::ReflectionProbeComponent probe{};
  probe.boxExtents = math::Vec3(halfSize, halfSize, halfSize);
  probe.cullingMask = 0U;
  const runtime::Entity entity = world.create_scene_object();
  return (entity != runtime::kInvalidEntity) &&
         world.add_reflection_probe_component(entity, probe);
}

/// The scene radiance behind the pixel (x, y), channel by channel: what the
/// display encoding and the curve show_plain_light picks made of it, undone.
inline std::array<float, 3> radiance_at(const CapturedFrame &frame, int x,
                                        int y) noexcept {
  std::array<float, 3> radiance{};
  for (std::uint32_t c = 0U; c < 3U; ++c) {
    // The capture keeps the picture file's byte order: blue, green, red.
    const float shown =
        math::srgb_to_linear(static_cast<float>(frame.channel(
                                 static_cast<std::uint32_t>(x),
                                 static_cast<std::uint32_t>(y), 2U - c)) /
                             255.0F);
    radiance[c] = shown / std::max(1.0F - shown, 1.0e-3F);
  }
  return radiance;
}

/// Which way a ball faces where a camera's view along the unit direction
/// `ray` meets it, `toBall` being the way from the camera to its middle and
/// the view one that does meet it.
///
/// The ball is the built-in sphere, twelve rows of twenty-four flat faces.
/// They lie up to a sixtieth of the radius inside the sphere, and a view
/// that enters that much later is thrown back up to two degrees another way.
/// The normals are the sphere's at the corners and blended between them, so
/// that everywhere the ball faces straight away from its middle.
inline math::Vec3 ball_normal(const math::Vec3 &toBall,
                              const math::Vec3 &ray) noexcept {
  constexpr int kRows = 12;
  constexpr int kColumns = 24;
  // How far a ring's straight edges come in from the ring at their middle.
  const float inset = std::cos(math::kDetPi / static_cast<float>(kColumns));
  // A view enters a convex shape through the last plane it meets of those
  // that face it.
  float entry = 0.0F;
  for (int row = 0; row < kRows; ++row) {
    const float upper = math::kDetPi * static_cast<float>(row) / kRows;
    const float lower = math::kDetPi * static_cast<float>(row + 1) / kRows;
    const float drop = std::cos(upper) - std::cos(lower);
    const float spread = (std::sin(lower) - std::sin(upper)) * inset;
    const float slant = std::hypot(drop, spread);
    const float out = drop / slant;
    const float up = spread / slant;
    const float distance =
        ((out * std::sin(upper) * inset) + (up * std::cos(upper))) *
        kBallRadius;
    for (int column = 0; column < kColumns; ++column) {
      const float turn =
          2.0F * math::kDetPi * (static_cast<float>(column) + 0.5F) / kColumns;
      const math::Vec3 face(out * std::cos(turn), up, out * std::sin(turn));
      const float towards = math::dot(face, ray);
      if (towards < 0.0F) {
        entry = std::max(entry, (distance + math::dot(face, toBall)) / towards);
      }
    }
  }
  return math::normalize(math::sub(math::mul(ray, entry), toBall));
}

/// One place on a ball: which way its surface faces, which way the camera's
/// view leaves it as off a mirror, and the scene radiance it shows.
struct BallReading final {
  math::Vec3 normal{};
  math::Vec3 reflected{};
  std::array<float, 3> radiance{};
};

/// Hands `take` a reading of the ball at `centre` as the camera at `eye`
/// sees it, one every `step` radians over all of it that faces the camera.
/// Each is of the place behind the middle of a pixel. The rim is left out,
/// where one pixel covers a wide sweep of directions.
template <typename Take>
void read_ball(const CapturedFrame &frame, const math::Vec3 &centre,
               const math::Vec3 &eye, float step, Take &&take) noexcept {
  constexpr float kLeastFacing = 0.3F;
  const int rows = static_cast<int>(std::lround(math::kDetPi / step));
  for (int row = 1; row < rows; ++row) {
    for (int column = 0; column < (2 * rows); ++column) {
      const float down = static_cast<float>(row) * step;
      const float around = static_cast<float>(column) * step;
      const math::Vec3 wanted(std::sin(down) * std::cos(around), std::cos(down),
                              std::sin(down) * std::sin(around));
      const math::Vec3 point =
          math::add(centre, math::mul(wanted, kBallRadius));
      int x = 0;
      int y = 0;
      if ((-math::dot(wanted, math::normalize(math::sub(point, eye))) <
           kLeastFacing) ||
          !pixel_of(frame, point, &x, &y)) {
        continue;
      }
      const math::Vec3 seen = pixel_ray(frame, x, y);
      const math::Vec3 normal = ball_normal(math::sub(centre, eye), seen);
      const float facing = -math::dot(normal, seen);
      take(BallReading{normal,
                       math::add(seen, math::mul(normal, 2.0F * facing)),
                       radiance_at(frame, x, y)});
    }
  }
}

} // namespace engine::tests
