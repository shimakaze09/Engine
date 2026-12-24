// Regression for #1670: an environment lights a scene from the side it is
// on. The environment's colour names the octant a direction lies in: red is
// 1 where x is positive and 0 elsewhere, green follows y and blue z. So each
// channel of a mirror shows the sign of one axis of the direction it
// reflects, and a white matt surface with the normal n sends back (1 + n) / 2
// of light, the cosine-weighted share of the directions it faces that are
// lit. A ball of each is measured all over against those two answers, which
// asks every face of the two cube maps the environment is baked into.
//
// The faces used to be drawn upside down on a device that fills a picture
// from its top: a mirror showed each face's ground over its sky, with a seam
// where two faces meet, and matt surfaces were lit from the wrong side.
// Under a reflection probe, whose captured faces were upside down as well,
// the two mistakes cancelled out in the mirror and left the soft light
// wrong, so the scene is measured again under one, on both lighting paths:
// each reads the maps with code of its own.

#include "../environment_picture.h"
#include "../gpu_scene_fixture.h"
#include "../lit_ball.h"

#include "engine/math/vec3.h"
#include "engine/renderer/command_buffer.h"
#include "reflection_probes_test_hooks.h"

#include <array>
#include <cmath>
#include <cstddef>
#include <cstdio>
#include <initializer_list>

namespace {

using engine::math::Vec3;
using engine::runtime::World;
using engine::tests::BallReading;
using engine::tests::CapturedFrame;

constexpr float kPi = 3.14159265358979F;

constexpr const char *kEnvironmentPath =
    "assets/environment_faces_gpu_octants.hdr";
constexpr const char *kEnvironmentGuid = "3c1e7a52-9d4b-4f60-a8c7-5b2f0e6d1a94";
constexpr int kPictureWidth = 64;
constexpr int kPictureHeight = 32;

/// The radiance of the picture's pixel (x, y). Its rows run from straight up
/// to straight down, and its columns once around the horizon from -X by way
/// of -Z, +X and +Z.
Vec3 octant_radiance(int x, int y) noexcept {
  const float turn =
      2.0F * kPi *
      (((static_cast<float>(x) + 0.5F) / static_cast<float>(kPictureWidth)) -
       0.5F);
  return {std::cos(turn) > 0.0F ? 1.0F : 0.0F,
          (y < (kPictureHeight / 2)) ? 1.0F : 0.0F,
          std::sin(turn) > 0.0F ? 1.0F : 0.0F};
}

/// The two balls, side by side before the camera.
constexpr Vec3 kMirrorAt(-1.1F, 0.0F, 0.0F);
constexpr Vec3 kMattAt(1.1F, 0.0F, 0.0F);
constexpr Vec3 kEye(0.0F, 0.0F, 3.2F);

/// The balls and nothing else: no light but the environment's.
bool build_scene(World &world) noexcept {
  return engine::tests::add_dark_sun(world) &&
         engine::tests::add_ball(world, kMirrorAt, 1.0F, 0.04F) &&
         engine::tests::add_ball(world, kMattAt, 0.0F, 1.0F) &&
         engine::tests::look_from(world, kEye, Vec3(0.0F, 0.0F, 0.0F));
}

/// The furthest a ball's light was from what its surface should send back.
struct Worst final {
  float error = 0.0F;
  Vec3 normal{};
  int samples = 0;
};

/// Measures the ball at `centre`, five degrees between readings. `expected`
/// gives a channel's radiance from the normal's and the reflected
/// direction's component along the channel's axis, or a negative number for
/// a place that has no one answer.
template <typename Expected>
Worst measure_ball(const CapturedFrame &frame, const Vec3 &centre,
                   Expected &&expected) noexcept {
  Worst worst{};
  engine::tests::read_ball(
      frame, centre, kEye, kPi / 36.0F, [&](const BallReading &reading) {
        const Vec3 &normal = reading.normal;
        const Vec3 &reflected = reading.reflected;
        const std::array<float, 3> wanted = {expected(normal.x, reflected.x),
                                             expected(normal.y, reflected.y),
                                             expected(normal.z, reflected.z)};
        for (std::size_t axis = 0U; axis < wanted.size(); ++axis) {
          if (wanted[axis] < 0.0F) {
            continue;
          }
          ++worst.samples;
          const float error = std::fabs(reading.radiance[axis] - wanted[axis]);
          if (error > worst.error) {
            worst.error = error;
            worst.normal = normal;
          }
        }
      });
  return worst;
}

/// Checks a ball's worst reading against `most`, the error allowed.
bool holds(const char *light, const char *path, const char *ball,
           const Worst &worst, float most) noexcept {
  std::printf(
      "%s, %s, %s ball: %d readings, the worst off by %.3f at the "
      "normal (%.2f, %.2f, %.2f)\n",
      light, path, ball, worst.samples, static_cast<double>(worst.error),
      static_cast<double>(worst.normal.x), static_cast<double>(worst.normal.y),
      static_cast<double>(worst.normal.z));
  if ((worst.samples > 1000) && (worst.error <= most)) {
    return true;
  }
  std::fprintf(stderr,
               "FAIL: under the %s on the %s path the %s ball is not "
               "lit from the side the environment is on\n",
               light, path, ball);
  return false;
}

/// Captures the scene lit by `light` on both lighting paths, into the files
/// `captures` names, and checks both balls. 0 when they hold, 20 when one
/// does not, 11 when no frame came back.
int check_scene(engine::EnginePipeline &pipeline, const char *light,
                const std::array<const char *, 2> &captures) noexcept {
  int result = 0;
  for (const bool deferred : {true, false}) {
    engine::tests::checked(engine::core::cvar_set_bool("r_deferred", deferred),
                           "r_deferred");
    CapturedFrame frame{};
    if (!engine::tests::settle_frames(pipeline, 20) ||
        !engine::tests::capture_presented_frame(
            pipeline, captures[deferred ? 0U : 1U], &frame)) {
      return 11;
    }
    const char *path = deferred ? "deferred" : "forward";
    // Within some nine degrees of the plane where a channel changes, the
    // mirror's own blur and the map's texels mix the two sides.
    constexpr float kSeam = 0.15F;
    const Worst mirror =
        measure_ball(frame, kMirrorAt, [](float, float reflected) {
          return (std::fabs(reflected) < kSeam)
                     ? -1.0F
                     : ((reflected > 0.0F) ? 1.0F : 0.0F);
        });
    const Worst matt = measure_ball(frame, kMattAt, [](float normal, float) {
      return 0.5F * (1.0F + normal);
    });
    // The soft light's bake sums few samples, and near some directions it
    // reads them all from the environment's coarsest copy: off by up to 0.23.
    if (!holds(light, path, "mirror", mirror, 0.1F) ||
        !holds(light, path, "matt", matt, 0.25F)) {
      result = 20;
    }
  }
  return result;
}

int run(engine::EnginePipeline &pipeline, World &world) noexcept {
  engine::tests::show_plain_light();
  if (!build_scene(world)) {
    return 10;
  }
  CapturedFrame probe{};
  if (!engine::tests::settle_frames(pipeline, 2) ||
      !engine::tests::capture_presented_frame(
          pipeline, "environment_faces_first.tga", &probe)) {
    std::printf("SKIPPED: the device returned no back-buffer readback\n");
    return 0;
  }

  if (!engine::tests::add_sky_light(world, kEnvironmentGuid)) {
    return 12;
  }
  const int underSky = check_scene(
      pipeline, "Sky Light",
      {"environment_faces_sky.tga", "environment_faces_sky_forward.tga"});
  if (engine::renderer::get_skybox_texture() ==
      engine::renderer::kInvalidTextureHandle) {
    std::fprintf(stderr, "FAIL: the Sky Light set no environment\n");
    return 13;
  }

  // Its box holds the camera.
  if (!engine::tests::add_sky_probe(world, 10.0F)) {
    return 14;
  }
  const int underProbe = check_scene(
      pipeline, "reflection probe",
      {"environment_faces_probe.tga", "environment_faces_probe_forward.tga"});
  engine::renderer::ReflectionProbeStatus status{};
  if (!engine::renderer::get_reflection_probe_status(0U, &status) ||
      !status.baked ||
      (engine::renderer::active_reflection_probe(
           engine::renderer::RenderViewId::Game) != 0)) {
    std::fprintf(stderr, "FAIL: the probe was not baked or not chosen\n");
    return 15;
  }
  return (underSky != 0) ? underSky : underProbe;
}

} // namespace

int main() {
  if (!engine::tests::enter_asset_root()) {
    std::fprintf(stderr, "FAIL: assets\n");
    return 1;
  }
  const engine::tests::EnvironmentPicture picture(kEnvironmentPath,
                                                  kEnvironmentGuid);
  if (!picture.write(kPictureWidth, kPictureHeight, &octant_radiance)) {
    std::fprintf(stderr, "FAIL: could not write the environment map\n");
    return 1;
  }
  return engine::tests::run_gpu_scene_test("environment_faces_gpu_test", &run);
}
