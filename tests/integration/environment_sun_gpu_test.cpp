// Regression for #1671: a small bright sun in an environment map lights a
// surface evenly. The environment is an even dim sky with a sun just over a
// degree wide that holds most of its light, as the clear skies photographed
// for this purpose do. A white matt ball under it has to take the sky's light
// plus the sun's by the cosine of the angle to it, wherever its surface
// faces. A metal ball has to show one highlight: the further a direction it
// reflects lies from the sun, the dimmer, as its roughness has it, and never
// brighter again.
//
// The bakes used to leave to the sampler how much of the environment one of
// their few samples stands for. It chose far too little, so a sample hit the
// sun or missed it, and the balls were covered in separate white blotches.
//
// The scene is measured under a Sky Light and again under a reflection
// probe, which bakes from its own capture of the sky: that one has none of
// the smaller copies of itself the Sky Light's map has.

#include "../environment_picture.h"
#include "../gpu_scene_fixture.h"
#include "../lit_ball.h"

#include "engine/math/vec3.h"
#include "engine/renderer/command_buffer.h"
#include "reflection_probes_test_hooks.h"

#include <algorithm>
#include <cmath>
#include <cstdio>
#include <vector>

namespace {

using engine::math::Vec3;
using engine::runtime::World;
using engine::tests::BallReading;
using engine::tests::CapturedFrame;

constexpr float kPi = 3.14159265358979F;

constexpr const char *kEnvironmentPath = "assets/environment_sun_gpu.hdr";
constexpr const char *kEnvironmentGuid = "7d20c9e4-51b8-4a3f-9e06-c84f1a7b3d52";
// A pixel is a third of a degree, as is a texel of the cube map the picture
// is loaded into: the sun covers about ten of either.
constexpr int kPictureWidth = 1024;
constexpr int kPictureHeight = 512;
constexpr float kSunRadius = 0.6F * kPi / 180.0F;

/// What the sky adds to every surface, and the sun to a matt one that faces
/// it.
constexpr float kSkyLight = 0.2F;
constexpr float kSunLight = 0.5F;

/// Towards the sun: up, a little to the right and to the camera's side. It
/// stands a degree from an edge of a cube map's face, so that the texels of
/// two faces share it, and off the middle of the fine strip's texel it falls
/// in: one that kept the light to itself would move the highlight there.
Vec3 sun_direction() noexcept {
  return engine::math::normalize(Vec3(0.17F, 0.955F, 1.0F));
}

/// The direction the picture's pixel (x, y) is seen in.
Vec3 pixel_direction(int x, int y) noexcept {
  const float down =
      kPi * (static_cast<float>(y) + 0.5F) / static_cast<float>(kPictureHeight);
  const float turn =
      2.0F * kPi *
      (((static_cast<float>(x) + 0.5F) / static_cast<float>(kPictureWidth)) -
       0.5F);
  return {std::sin(down) * std::cos(turn), std::cos(down),
          std::sin(down) * std::sin(turn)};
}

bool in_sun(int x, int y) noexcept {
  return engine::math::dot(pixel_direction(x, y), sun_direction()) >
         std::cos(kSunRadius);
}

/// Writes the environment. The sun is as bright as it takes for its pixels
/// to add kSunLight to a white matt surface facing it: such a surface sends
/// on the radiance times the solid angle it comes from, over pi.
bool write_environment(
    const engine::tests::EnvironmentPicture &picture) noexcept {
  constexpr float kStep = kPi / static_cast<float>(kPictureHeight);
  float solidAngle = 0.0F;
  for (int y = 0; y < kPictureHeight; ++y) {
    const float down = (static_cast<float>(y) + 0.5F) * kStep;
    for (int x = 0; x < kPictureWidth; ++x) {
      solidAngle += in_sun(x, y) ? (std::sin(down) * kStep * kStep) : 0.0F;
    }
  }
  const float sun = kSunLight * kPi / solidAngle;
  return picture.write(kPictureWidth, kPictureHeight, [sun](int x, int y) {
    const float radiance = in_sun(x, y) ? sun : kSkyLight;
    return Vec3(radiance, radiance, radiance);
  });
}

/// The three balls, side by side before the camera, and the roughness of
/// the two metal ones: the default reflections hold a level for each, and
/// none for a highlight narrower than the second's.
constexpr Vec3 kMattAt(-2.2F, 0.0F, 0.0F);
constexpr Vec3 kRoughAt(0.0F, 0.0F, 0.0F);
constexpr Vec3 kGlossyAt(2.2F, 0.0F, 0.0F);
constexpr float kRoughRoughness = 0.5F;
constexpr float kGlossyRoughness = 0.25F;
constexpr Vec3 kEye(0.0F, 0.0F, 4.6F);

/// Two and a half degrees between readings: a blotch was three or more wide.
constexpr float kReadingStep = kPi / 72.0F;

bool build_scene(World &world) noexcept {
  return engine::tests::add_dark_sun(world) &&
         engine::tests::add_ball(world, kMattAt, 0.0F, 1.0F) &&
         engine::tests::add_ball(world, kRoughAt, 1.0F, kRoughRoughness) &&
         engine::tests::add_ball(world, kGlossyAt, 1.0F, kGlossyRoughness) &&
         engine::tests::look_from(world, kEye, Vec3(0.0F, 0.0F, 0.0F));
}

/// Whether the matt ball's light is the sky's and the cosine's share of the
/// sun's wherever its surface faces, to within a tenth of the sun's. The
/// gloss a white surface keeps however matt it is takes three hundredths of
/// that, the texels the light is summed from three more, and one step of the
/// picture's eight bits is worth another three.
bool matt_ball_is_even(const CapturedFrame &frame, const char *light) {
  const Vec3 sun = sun_direction();
  int readings = 0;
  float worst = 0.0F;
  Vec3 worstNormal{};
  engine::tests::read_ball(
      frame, kMattAt, kEye, kReadingStep, [&](const BallReading &reading) {
        const float cosine = engine::math::dot(reading.normal, sun);
        const float wanted = kSkyLight + (kSunLight * std::max(cosine, 0.0F));
        const float error = std::fabs(reading.radiance[1] - wanted);
        ++readings;
        if (error > worst) {
          worst = error;
          worstNormal = reading.normal;
        }
      });
  std::printf("%s, matt ball: %d readings, the worst off by %.3f of the "
              "sun's light at the normal (%.2f, %.2f, %.2f)\n",
              light, readings, static_cast<double>(worst / kSunLight),
              static_cast<double>(worstNormal.x),
              static_cast<double>(worstNormal.y),
              static_cast<double>(worstNormal.z));
  constexpr float kTolerance = 0.1F;
  if ((readings > 1500) && (worst <= (kTolerance * kSunLight))) {
    return true;
  }
  std::fprintf(stderr,
               "FAIL: under the %s the matt ball is not lit by the cosine\n",
               light);
  return false;
}

/// A radiance as the picture shows it, from 0 to 1.
float shown_as(float radiance) noexcept { return radiance / (1.0F + radiance); }

/// A metal ball, and what it calls itself in the test's output.
struct MetalBall final {
  const char *name = "";
  Vec3 centre{};
  float roughness = 0.0F;
};

/// What light at `cosine` from the direction a metal of `roughness` reflects
/// counts for in what the metal sends back: the GGX lobe seen along the
/// normal, times the cosine.
float lobe_weight(float cosine, float roughness) noexcept {
  const float a = roughness * roughness;
  const float spread = (0.5F * (1.0F + cosine) * ((a * a) - 1.0F)) + 1.0F;
  return std::max(cosine, 0.0F) / (spread * spread);
}

/// The lobe's weight over every direction, summed in rings around the one
/// reflected.
float whole_lobe(float roughness) noexcept {
  constexpr int kRings = 4096;
  float whole = 0.0F;
  for (int ring = 0; ring < kRings; ++ring) {
    whole += lobe_weight((static_cast<float>(ring) + 0.5F) / kRings, roughness);
  }
  return whole * 2.0F * kPi / kRings;
}

/// One reading of a metal ball: the cosine of the angle from the sun to the
/// direction reflected there, and the light as the picture shows it.
struct HighlightReading final {
  float cosine = 0.0F;
  float shown = 0.0F;
};

/// The ball's readings, from the sun's reflection outwards.
std::vector<HighlightReading> read_highlight(const CapturedFrame &frame,
                                             const MetalBall &ball) {
  std::vector<HighlightReading> readings;
  const Vec3 sun = sun_direction();
  engine::tests::read_ball(
      frame, ball.centre, kEye, kReadingStep, [&](const BallReading &reading) {
        readings.push_back({engine::math::dot(reading.reflected, sun),
                            shown_as(reading.radiance[1])});
      });
  std::sort(readings.begin(), readings.end(),
            [](const HighlightReading &a, const HighlightReading &b) {
              return a.cosine > b.cosine;
            });
  return readings;
}

/// The most a ball's readings were off one way, in shares of the picture's
/// range, and the angle from the sun where they were.
struct WorstShown final {
  float off = 0.0F;
  float cosine = 1.0F;

  void take(float value, float at) noexcept {
    if (value > off) {
      off = value;
      cosine = at;
    }
  }
  [[nodiscard]] double degrees() const noexcept {
    return static_cast<double>(std::acos(std::clamp(cosine, -1.0F, 1.0F)) *
                               180.0F / kPi);
  }
};

/// Whether `ball` shows one highlight: each reading is as bright as the
/// sky's light and the lobe's share of the sun's make it, and none is
/// brighter than the dimmest one nearer the sun. A metal gives back less
/// than it takes in, the rougher it is and the further its surface turns
/// away the less, and never more: the rough one loses up to five and a half
/// hundredths of the picture's range, and three of those come and go between
/// the ball's middle and its rim, as a rise.
bool shows_one_highlight(const CapturedFrame &frame, const char *light,
                         const MetalBall &ball) {
  const std::vector<HighlightReading> readings = read_highlight(frame, ball);
  const float sunShare = kSunLight * kPi / whole_lobe(ball.roughness);
  WorstShown lost{};
  WorstShown gained{};
  WorstShown rise{};
  float dimmest = 1.0F;
  for (const HighlightReading &reading : readings) {
    const float wanted = shown_as(
        kSkyLight + (sunShare * lobe_weight(reading.cosine, ball.roughness)));
    lost.take(wanted - reading.shown, reading.cosine);
    gained.take(reading.shown - wanted, reading.cosine);
    dimmest = std::min(dimmest, reading.shown);
    rise.take(reading.shown - dimmest, reading.cosine);
  }
  std::printf("%s, %s ball: %d readings, at most %.3f too dim (%.0f degrees "
              "from the sun's reflection), %.3f too bright (%.0f), a rise of "
              "%.3f (%.0f)\n",
              light, ball.name, static_cast<int>(readings.size()),
              static_cast<double>(lost.off), lost.degrees(),
              static_cast<double>(gained.off), gained.degrees(),
              static_cast<double>(rise.off), rise.degrees());
  constexpr float kMostLost = 0.065F;
  constexpr float kMostGained = 0.015F;
  constexpr float kMostRise = 0.04F;
  if ((readings.size() > 1500U) && (lost.off <= kMostLost) &&
      (gained.off <= kMostGained) && (rise.off <= kMostRise)) {
    return true;
  }
  std::fprintf(stderr,
               "FAIL: under the %s the %s ball does not show one highlight\n",
               light, ball.name);
  return false;
}

/// Captures the scene lit by `light` into `capture` and checks the balls. 0
/// when they hold, 20 when one does not, 11 when no frame came back.
int check_scene(engine::EnginePipeline &pipeline, const char *light,
                const char *capture) {
  CapturedFrame frame{};
  if (!engine::tests::settle_frames(pipeline, 20) ||
      !engine::tests::capture_presented_frame(pipeline, capture, &frame)) {
    return 11;
  }
  const bool matt = matt_ball_is_even(frame, light);
  const bool rough = shows_one_highlight(
      frame, light, MetalBall{"rough metal", kRoughAt, kRoughRoughness});
  const bool glossy = shows_one_highlight(
      frame, light, MetalBall{"glossy metal", kGlossyAt, kGlossyRoughness});
  return (matt && rough && glossy) ? 0 : 20;
}

int run(engine::EnginePipeline &pipeline, World &world) {
  engine::tests::show_plain_light();
  if (!build_scene(world)) {
    return 10;
  }
  CapturedFrame first{};
  if (!engine::tests::settle_frames(pipeline, 2) ||
      !engine::tests::capture_presented_frame(
          pipeline, "environment_sun_first.tga", &first)) {
    std::printf("SKIPPED: the device returned no back-buffer readback\n");
    return 0;
  }

  if (!engine::tests::add_sky_light(world, kEnvironmentGuid)) {
    return 12;
  }
  const int underSky =
      check_scene(pipeline, "Sky Light", "environment_sun_sky.tga");
  if (engine::renderer::get_skybox_texture() ==
      engine::renderer::kInvalidTextureHandle) {
    std::fprintf(stderr, "FAIL: the Sky Light set no environment\n");
    return 13;
  }

  if (!engine::tests::add_sky_probe(world, 10.0F)) {
    return 14;
  }
  const int underProbe =
      check_scene(pipeline, "reflection probe", "environment_sun_probe.tga");
  if (engine::renderer::active_reflection_probe(
          engine::renderer::RenderViewId::Game) != 0) {
    std::fprintf(stderr, "FAIL: the probe does not light the scene\n");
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
  if (!write_environment(picture)) {
    std::fprintf(stderr, "FAIL: could not write the environment map\n");
    return 1;
  }
  return engine::tests::run_gpu_scene_test("environment_sun_gpu_test", &run);
}
