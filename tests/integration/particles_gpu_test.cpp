// Verifies on a real render device that a ParticleEmitter's particles are
// drawn: the production pipeline steps each emitter in play, lays its
// particles out as the Game view's draw list, and the particle pass draws
// them as camera-facing billboards with their asset's blend, depth tested
// against the opaque scene and, on the deferred path, softened where they
// meet it.
//
// The camera looks down -Z at a black backdrop whose face is 6 m away.
// Four single-particle emitters, untextured (a round dot), hang in front
// of it:
//
// - a red additive one, 2 m clear of the backdrop with 0.2 m softness:
//   it shows red at full strength, so the soft fade leaves alone a
//   particle nowhere near geometry;
// - a green alpha one: it shows green over the black;
// - a red additive one behind a black cube: the cube hides it, so the
//   pass tested the opaque depth;
// - a red additive one 0.2 m in front of the backdrop with 2 m softness:
//   on the deferred path it shows about a tenth of its light, well under
//   the clear red one.
//
// The first three hold on the forward path too; it softens nothing. The
// Particle System assets and their sidecars are written into the asset
// directory before bootstrap, where the mount walk catalogues them.

#include "../cvar_int.h"
#include "../gpu_scene_fixture.h"

#include "engine/content/asset_identity.h"
#include "engine/core/simulation_clock.h"

#include <cmath>
#include <cstdio>
#include <filesystem>
#include <fstream>
#include <string>
#include <system_error>

namespace {

using engine::runtime::Entity;
using engine::runtime::kInvalidEntity;
using engine::runtime::World;
using engine::tests::CapturedFrame;

constexpr const char *kFolder = "assets/particles_gpu_test";
constexpr const char *kClearPath = "assets/particles_gpu_test/clear.particles";
constexpr const char *kGreenPath = "assets/particles_gpu_test/green.particles";
constexpr const char *kHiddenPath = "assets/particles_gpu_test/hidden.particles";
constexpr const char *kSoftPath = "assets/particles_gpu_test/soft.particles";
constexpr const char *kClearGuid = "3f8a61d2-5b7c-4e19-a0d4-6c2e9b8f1a37";
constexpr const char *kGreenGuid = "4a9b72e3-6c8d-4f2a-b1e5-7d3fac902b48";
constexpr const char *kHiddenGuid = "5bac83f4-7d9e-403b-82f6-8e40bda13c59";
constexpr const char *kSoftGuid = "6cbd94a5-8eaf-414c-93a7-9f51ceb24d6a";

/// Where each particle hangs, in metres; the camera sits at the origin.
constexpr float kNear = 4.0F;
constexpr float kSide = 1.2F;
/// Between the cube's back face (4.5 m) and the backdrop (6 m), so only
/// the cube can hide it.
constexpr float kHiddenDepth = 5.0F;
/// The backdrop is a cube 12 m wide centred 12 m away, so its face is 6 m
/// away; the soft particle sits 0.2 m in front of it, above the cube.
constexpr float kBackdropCentre = 12.0F;
constexpr float kBackdropWidth = 12.0F;
constexpr float kSoftDepth = 5.8F;
constexpr float kSoftHeight = 1.0F;
/// The Camera's default vertical field of view.
constexpr float kFovRadians = 1.0471975512F;

// A red particle at full strength reaches about 230 after the ACES curve
// and sRGB encoding; a tenth of it about 100. A dot's centre is opaque,
// so the visible ones must clear half of full strength, the hidden one
// stay under a sixth of it, and the soft one under seven tenths of the
// clear one, which a fade that never engaged cannot meet.
constexpr double kMinVisible = 115.0;
constexpr double kMaxHidden = 40.0;
constexpr double kMaxSoftRatio = 0.7;

bool write_text(const std::string &path, const std::string &text) {
  std::ofstream file(path, std::ios::binary | std::ios::trunc);
  file << text;
  file.close();
  return !file.fail();
}

std::string meta(const char *guid) {
  return std::string("{\"schemaVersion\": 1, \"guid\": \"") + guid + "\"}\n";
}

/// One particle at the emitter that never moves or fades: a burst of one
/// at the start of a single cycle, living far longer than the test.
std::string system(const char *rgba, const char *blend, const char *size,
                   const char *softness) {
  return std::string("{\"version\": 1, \"maxParticles\": 1, \"duration\": 1, "
                     "\"looping\": false, \"rate\": 0, "
                     "\"bursts\": [{\"time\": 0, \"count\": 1}], "
                     "\"shape\": \"point\", \"lifetime\": [1000, 1000], "
                     "\"speed\": [0, 0], \"size\": [") +
         size + ", " + size + "], \"colorOverLife\": [{\"t\": 0, \"color\": [" +
         rgba + "]}, {\"t\": 1, \"color\": [" + rgba + "]}], \"blend\": \"" +
         blend + "\", \"softness\": " + softness + "}";
}

bool write_project_files() {
  std::error_code ec{};
  std::filesystem::create_directories(kFolder, ec);
  return !ec &&
         write_text(std::string(kClearPath) + ".meta", meta(kClearGuid)) &&
         write_text(std::string(kGreenPath) + ".meta", meta(kGreenGuid)) &&
         write_text(std::string(kHiddenPath) + ".meta", meta(kHiddenGuid)) &&
         write_text(std::string(kSoftPath) + ".meta", meta(kSoftGuid)) &&
         write_text(kClearPath, system("1, 0, 0, 1", "additive", "1.5", "0.2")) &&
         write_text(kGreenPath, system("0, 1, 0, 1", "alpha", "1.5", "0")) &&
         write_text(kHiddenPath, system("1, 0, 0, 1", "additive", "1", "0")) &&
         write_text(kSoftPath, system("1, 0, 0, 1", "additive", "1", "2"));
}

void remove_project_files() {
  std::error_code ec{};
  std::filesystem::remove_all(kFolder, ec);
}

Entity add_emitter(World &world, const engine::math::Vec3 &position,
                   const char *guidText) {
  engine::runtime::ParticleEmitterComponent emitter{};
  if (!engine::content::parse_asset_guid(guidText, &emitter.systemRef.guid)) {
    return kInvalidEntity;
  }
  engine::runtime::Transform transform{};
  transform.position = position;
  const Entity entity = world.create_scene_object(transform);
  return ((entity != kInvalidEntity) &&
          world.add_particle_emitter(entity, emitter))
             ? entity
             : kInvalidEntity;
}

bool author_scene(World &world) {
  using engine::math::Vec3;
  const Vec3 black(0.0F, 0.0F, 0.0F);
  engine::runtime::Transform backdrop{};
  backdrop.position = Vec3(0.0F, 0.0F, -kBackdropCentre);
  backdrop.scale = Vec3(kBackdropWidth, kBackdropWidth, kBackdropWidth);
  engine::runtime::Transform blocker{};
  blocker.position = Vec3(0.0F, 0.0F, -kNear);
  return (engine::tests::add_builtin_mesh(world, "builtin://cube", backdrop,
                                          black) != kInvalidEntity) &&
         (engine::tests::add_builtin_mesh(world, "builtin://cube", blocker,
                                          black) != kInvalidEntity) &&
         (add_emitter(world, Vec3(-kSide, 0.0F, -kNear), kClearGuid) !=
          kInvalidEntity) &&
         (add_emitter(world, Vec3(kSide, 0.0F, -kNear), kGreenGuid) !=
          kInvalidEntity) &&
         (add_emitter(world, Vec3(0.0F, 0.0F, -kHiddenDepth), kHiddenGuid) !=
          kInvalidEntity) &&
         (add_emitter(world, Vec3(0.0F, kSoftHeight, -kSoftDepth),
                      kSoftGuid) != kInvalidEntity) &&
         engine::tests::look_from(world, Vec3(0.0F, 0.0F, 0.0F),
                                  Vec3(0.0F, 0.0F, -1.0F));
}

/// The pixel a point in front of the camera lands on.
struct Pixel final {
  int x = 0;
  int y = 0;
};

Pixel project(const CapturedFrame &frame, float x, float y, float depth) {
  const float tanHalf = std::tan(kFovRadians * 0.5F);
  const float aspect =
      static_cast<float>(frame.width) / static_cast<float>(frame.height);
  const float ndcX = x / (depth * tanHalf * aspect);
  const float ndcY = y / (depth * tanHalf);
  return Pixel{
      static_cast<int>((ndcX * 0.5F + 0.5F) * static_cast<float>(frame.width)),
      static_cast<int>((0.5F - ndcY * 0.5F) *
                       static_cast<float>(frame.height))};
}

/// The mean of one channel (0 blue, 1 green, 2 red) over a 7 x 7 block.
double level(const CapturedFrame &frame, Pixel centre, std::uint32_t channel) {
  constexpr int kRadius = 3;
  return engine::tests::mean_channel(
      frame, channel, static_cast<std::uint32_t>(centre.x - kRadius),
      static_cast<std::uint32_t>(centre.y - kRadius),
      static_cast<std::uint32_t>(centre.x + kRadius + 1),
      static_cast<std::uint32_t>(centre.y + kRadius + 1));
}

/// The levels the checks read from one frame.
struct Levels final {
  double clearRed = 0.0;
  double clearGreen = 0.0;
  double greenGreen = 0.0;
  double greenRed = 0.0;
  double hiddenRed = 0.0;
  double softRed = 0.0;
};

Levels read_levels(const CapturedFrame &frame) {
  const Pixel clear = project(frame, -kSide, 0.0F, kNear);
  const Pixel green = project(frame, kSide, 0.0F, kNear);
  const Pixel hidden = project(frame, 0.0F, 0.0F, kHiddenDepth);
  const Pixel soft = project(frame, 0.0F, kSoftHeight, kSoftDepth);
  Levels levels{};
  levels.clearRed = level(frame, clear, 2U);
  levels.clearGreen = level(frame, clear, 1U);
  levels.greenGreen = level(frame, green, 1U);
  levels.greenRed = level(frame, green, 2U);
  levels.hiddenRed = level(frame, hidden, 2U);
  levels.softRed = level(frame, soft, 2U);
  return levels;
}

/// The checks both paths share; 0 when they hold.
int check_drawn(const Levels &levels, const char *path) {
  std::printf("%s: clear red %.1f (green %.1f), alpha green %.1f (red %.1f), "
              "hidden red %.1f, soft red %.1f\n",
              path, levels.clearRed, levels.clearGreen, levels.greenGreen,
              levels.greenRed, levels.hiddenRed, levels.softRed);
  if ((levels.clearRed < kMinVisible) || (levels.clearGreen > kMaxHidden)) {
    std::fprintf(stderr, "FAIL (%s): the additive red particle is not drawn "
                         "red\n", path);
    return 11;
  }
  if ((levels.greenGreen < kMinVisible) || (levels.greenRed > kMaxHidden)) {
    std::fprintf(stderr, "FAIL (%s): the alpha green particle is not drawn "
                         "green\n", path);
    return 12;
  }
  if (levels.hiddenRed > kMaxHidden) {
    std::fprintf(stderr, "FAIL (%s): a particle behind the cube shows "
                         "through it\n", path);
    return 13;
  }
  return 0;
}

int capture(engine::EnginePipeline &pipeline, const char *file,
            CapturedFrame *frame) {
  return (engine::tests::settle_frames(pipeline, 30) &&
          engine::tests::capture_presented_frame(pipeline, file, frame))
             ? 0
             : -1;
}

int run(engine::EnginePipeline &pipeline, World &world) noexcept {
  using engine::tests::checked;
  checked(engine::core::cvar_set_string("r_fog_mode", "off"), "r_fog_mode");
  checked(engine::core::cvar_set_bool("r_height_fog", false), "r_height_fog");
  checked(engine::core::cvar_set_bool("r_bloom", false), "r_bloom");
  checked(engine::core::cvar_set_bool("r_ssao", false), "r_ssao");
  checked(engine::core::cvar_set_bool("r_fxaa", false), "r_fxaa");
  checked(engine::core::cvar_set_bool("r_auto_exposure", false),
          "r_auto_exposure");
  checked(engine::core::cvar_set_float("r_exposure", 1.0F), "r_exposure");
  checked(engine::tests::set_cvar_int("r_tonemap_operator", 1),
          "r_tonemap_operator");
  // Each frame is exactly one fixed step, so the bursts have fired by the
  // first capture on any machine.
  if (!pipeline.set_frame_delta_override(engine::core::kFixedDeltaSeconds) ||
      !author_scene(world)) {
    return 10;
  }

  CapturedFrame deferred{};
  if (capture(pipeline, "particles_deferred.tga", &deferred) != 0) {
    std::printf("SKIPPED: the device returned no back-buffer readback\n");
    return 0;
  }
  const Levels deferredLevels = read_levels(deferred);
  int result = check_drawn(deferredLevels, "deferred");
  if ((result == 0) &&
      (deferredLevels.softRed > kMaxSoftRatio * deferredLevels.clearRed)) {
    std::fprintf(stderr, "FAIL (deferred): a soft particle meeting the "
                         "backdrop is not faded\n");
    result = 14;
  }

  checked(engine::core::cvar_set_bool("r_deferred", false), "r_deferred");
  CapturedFrame forward{};
  if (result == 0) {
    if (capture(pipeline, "particles_forward.tga", &forward) != 0) {
      std::fprintf(stderr, "FAIL: the forward frame could not be read back "
                           "after the deferred one was\n");
      result = 15;
    } else {
      result = check_drawn(read_levels(forward), "forward");
    }
  }
  pipeline.clear_frame_delta_override();
  return result;
}

} // namespace

int main() {
  if (!engine::tests::enter_asset_root() || !write_project_files()) {
    std::fprintf(stderr, "FAIL: could not write the test particle systems\n");
    remove_project_files();
    return 1;
  }
  const int result =
      engine::tests::run_gpu_scene_test("particles_gpu_test", &run);
  remove_project_files();
  return result;
}
