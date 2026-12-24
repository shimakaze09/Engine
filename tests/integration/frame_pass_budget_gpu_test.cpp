// Pins the renderer's worst frame inside the render device's pass budget
// (DeviceCaps::maxFramePasses, bgfx's views less the frame's own). A pass
// past the budget is dropped and draws nothing, so a scene that asks for
// everything at once must still fit. This scene does: the Game view and
// the editor's Scene view, each deferred with its four cascades, temporal
// AA, SSAO, bloom, auto exposure, and a camera post profile with depth of
// field and motion blur; four shadowed spot lights and four shadowed point
// lights (each point light six faces), the most of each the renderer
// shadows; eight scene captures, the most it draws; a reflection probe,
// whose bake takes the frame it appears in; and particles. The device
// counts each frame's passes, and the most any frame opened must stay
// below the budget, with at least the shadow and capture passes the scene
// asks for, so a scene that silently drew less is not mistaken for a
// frame that fits.
//
// The third view, which the pipeline warm-up draws into and nobody sees,
// waits for a frame with passes to spare and must not open more than it
// waits for. The device refuses nothing the scene asks of it either: every
// view's render targets fit the device's, also in the frame that makes the
// Scene view's anew because its panel changed size.
//
// A device that sets no budget, or no frame at all, is a stated skip.

#include "../gpu_scene_fixture.h"

#include "engine/core/engine_stats.h"
#include "engine/core/logging.h"
#include "engine/renderer/scene_capture.h"
#include "engine/renderer/shadow_map.h"
#include "pipeline_warmup.h"

#include <algorithm>
#include <cstddef>
#include <cstdint>
#include <cstdio>
#include <filesystem>
#include <fstream>
#include <string>
#include <system_error>
#include <vector>

namespace {

using engine::runtime::Entity;
using engine::runtime::kInvalidEntity;
using engine::runtime::World;
using engine::math::Vec3;

constexpr const char *kFolder = "assets/frame_pass_budget_test";
constexpr const char *kProfilePath =
    "assets/frame_pass_budget_test/everything.postprofile";
constexpr const char *kProfileGuid = "b7e1c3a9-4d2f-4a8e-9c61-2f5d8e0a7b34";
constexpr const char *kParticlesPath =
    "assets/frame_pass_budget_test/sparks.particles";
constexpr const char *kParticlesGuid = "c8f2d4ba-5e3a-4b9f-8d72-3a6e9f1b8c45";

bool write_text(const char *path, const std::string &text) {
  std::ofstream out(path, std::ios::binary | std::ios::trunc);
  out << text;
  return static_cast<bool>(out);
}

std::string meta(const char *guid) {
  return std::string("{\"schemaVersion\": 1, \"guid\": \"") + guid + "\"}\n";
}

bool write_project_files() {
  std::error_code ec{};
  std::filesystem::create_directories(kFolder, ec);
  const std::string profile =
      "{\"version\": 1, \"depthOfField\": {\"enabled\": true, "
      "\"focusDistance\": 6, \"fStop\": 2, \"focalLength\": 50}, "
      "\"motionBlur\": {\"enabled\": true, \"shutter\": 0.5, "
      "\"maxBlur\": 0.05}}";
  const std::string particles =
      "{\"version\": 1, \"maxParticles\": 64, \"duration\": 1, "
      "\"looping\": true, \"rate\": 32, \"shape\": \"point\", "
      "\"lifetime\": [1, 1], \"speed\": [1, 2], \"size\": [0.2, 0.2], "
      "\"colorOverLife\": [{\"t\": 0, \"color\": [1, 0.6, 0.2, 1]}, "
      "{\"t\": 1, \"color\": [1, 0.6, 0.2, 0]}], \"blend\": \"additive\", "
      "\"softness\": 0.5}";
  return !ec &&
         write_text((std::string(kProfilePath) + ".meta").c_str(),
                    meta(kProfileGuid)) &&
         write_text(kProfilePath, profile) &&
         write_text((std::string(kParticlesPath) + ".meta").c_str(),
                    meta(kParticlesGuid)) &&
         write_text(kParticlesPath, particles);
}

void remove_project_files() {
  std::error_code ec{};
  std::filesystem::remove_all(kFolder, ec);
}

engine::runtime::Transform at(const Vec3 &position) noexcept {
  engine::runtime::Transform transform{};
  transform.position = position;
  return transform;
}

/// A floor and a ring of cubes for every light to cast onto.
bool add_geometry(World &world) noexcept {
  if (engine::tests::add_builtin_mesh(
          world, "builtin://plane", engine::tests::framed_floor_transform(40.0F),
          Vec3(0.8F, 0.8F, 0.8F)) == kInvalidEntity) {
    return false;
  }
  for (int i = 0; i < 8; ++i) {
    const float x = static_cast<float>((i % 4) * 4) - 6.0F;
    const float z = (i < 4) ? -3.0F : 3.0F;
    if (engine::tests::add_builtin_mesh(world, "builtin://cube",
                                        at(Vec3(x, 1.0F, z)),
                                        Vec3(0.6F, 0.5F, 0.4F)) ==
        kInvalidEntity) {
      return false;
    }
  }
  return true;
}

/// The sun, and the most spot and point lights the renderer shadows,
/// every one casting.
bool add_lights(World &world) noexcept {
  const Entity sun = world.create_scene_object();
  engine::runtime::LightComponent sunLight{};
  sunLight.direction = Vec3(0.4F, -1.0F, 0.3F);
  if ((sun == kInvalidEntity) || !world.add_light_component(sun, sunLight)) {
    return false;
  }
  for (std::size_t i = 0U; i < engine::renderer::kMaxSpotShadowLights; ++i) {
    const Entity lamp = world.create_scene_object(
        at(Vec3(static_cast<float>(i) * 4.0F - 6.0F, 5.0F, -3.0F)));
    engine::runtime::SpotLightComponent spot{};
    spot.direction = Vec3(0.0F, -1.0F, 0.0F);
    spot.intensity = 4.0F;
    spot.radius = 12.0F;
    spot.castShadow = true;
    if ((lamp == kInvalidEntity) || !world.add_spot_light_component(lamp, spot)) {
      return false;
    }
  }
  for (std::size_t i = 0U; i < engine::renderer::kMaxPointShadowLights; ++i) {
    const Entity lamp = world.create_scene_object(
        at(Vec3(static_cast<float>(i) * 4.0F - 6.0F, 3.0F, 3.0F)));
    engine::runtime::PointLightComponent point{};
    point.intensity = 4.0F;
    point.radius = 10.0F;
    point.castShadow = true;
    if ((lamp == kInvalidEntity) ||
        !world.add_point_light_component(lamp, point)) {
      return false;
    }
  }
  return true;
}

/// The most scene captures the renderer draws, a reflection probe and a
/// particle emitter.
bool add_captures_probe_and_particles(World &world) noexcept {
  for (std::size_t i = 0U; i < engine::renderer::kMaxSceneCaptures; ++i) {
    const Entity capture = world.create_scene_object(
        at(Vec3(static_cast<float>(i) * 2.0F - 7.0F, 2.0F, 8.0F)));
    if ((capture == kInvalidEntity) ||
        !world.add_scene_capture_component(
            capture, engine::runtime::SceneCaptureComponent{})) {
      return false;
    }
  }
  const Entity probeEntity = world.create_scene_object(at(Vec3(0.0F, 2.0F, 0.0F)));
  engine::runtime::ReflectionProbeComponent probe{};
  probe.boxExtents = Vec3(10.0F, 10.0F, 10.0F);
  probe.radius = 50.0F;
  engine::runtime::ParticleEmitterComponent emitter{};
  const Entity sparks = world.create_scene_object(at(Vec3(0.0F, 1.0F, 0.0F)));
  return (probeEntity != kInvalidEntity) && (sparks != kInvalidEntity) &&
         world.add_reflection_probe_component(probeEntity, probe) &&
         engine::content::parse_asset_guid(kParticlesGuid,
                                           &emitter.systemRef.guid) &&
         world.add_particle_emitter(sparks, emitter);
}

/// The game's camera, seeing it all through the profile that turns depth
/// of field and motion blur on.
bool add_camera(World &world) noexcept {
  engine::runtime::Transform transform{};
  transform.position = Vec3(0.0F, 7.0F, 12.0F);
  if (!engine::math::look_rotation(engine::math::sub(Vec3(0.0F, 0.0F, 0.0F),
                                                     transform.position),
                                   Vec3(0.0F, 1.0F, 0.0F),
                                   &transform.rotation)) {
    return false;
  }
  const Entity owner = world.create_scene_object(transform);
  engine::runtime::CameraComponent camera{};
  camera.blendSpeed = 1000.0F;
  camera.priority = 10.0F;
  return (owner != kInvalidEntity) &&
         engine::content::parse_asset_guid(kProfileGuid,
                                           &camera.postProfileRef.guid) &&
         world.add_camera_component(owner, camera);
}

/// Frames in which the scene bakes its environment and draws every kind of
/// draw ahead, and frames after the Scene view's panel changed size.
constexpr std::size_t kFramesToSettle = 20U;
constexpr std::size_t kFramesResized = 10U;

int g_sceneViewWidth = 320;

/// The editor's Scene view, from the other side of the scene.
bool scene_view(engine::renderer::RenderViewDesc *outView) noexcept {
  outView->camera.position = Vec3(-12.0F, 8.0F, -10.0F);
  outView->camera.target = Vec3(0.0F, 0.0F, 0.0F);
  outView->width = g_sceneViewWidth;
  outView->height = 200;
  return true;
}

/// Counts the errors logged while the scene runs, and keeps the first.
struct ErrorsLogged final {
  int count = 0;
  std::string first;
};

void keep_error(engine::core::LogLevel level, const char *channel,
                const char *message, void *errors) noexcept {
  if (level != engine::core::LogLevel::Error) {
    return;
  }
  auto *kept = static_cast<ErrorsLogged *>(errors);
  if (kept->count == 0) {
    kept->first = std::string(channel) + ": " + message;
  }
  ++kept->count;
}

/// Runs `count` frames one at a time, since the device reports a frame's
/// passes once it is submitted, and adds each frame's to `opened`.
bool run_frames(engine::EnginePipeline &pipeline, std::size_t count,
                std::vector<std::uint32_t> *opened) {
  opened->reserve(opened->size() + count);
  for (std::size_t frame = 0U; frame < count; ++frame) {
    if (!pipeline.execute_frame()) {
      return false;
    }
    const std::uint32_t passes =
        engine::renderer::render_device()->debug_stats().framePasses;
    std::printf("frame %zu: %u passes\n", opened->size(), passes);
    opened->push_back(passes);
  }
  return true;
}

/// The passes the scene's shadow maps and captures open at the least: a
/// cascade per view that shows it, a spot map, a point light's six faces, a
/// capture.
constexpr std::uint32_t kShownViews = 2U;
constexpr std::uint32_t kPassesAsked = static_cast<std::uint32_t>(
    (engine::renderer::kShadowCascadeCount * kShownViews) +
    engine::renderer::kMaxSpotShadowLights +
    (engine::renderer::kMaxPointShadowLights * 6U) +
    engine::renderer::kMaxSceneCaptures);

/// Holds what the frames opened against the budget; 0 when it all fits.
int check_passes(const std::vector<std::uint32_t> &opened,
                 std::uint32_t settled) {
  using engine::runtime::PipelineWarmup;
  const engine::renderer::RenderDevice *dev = engine::renderer::render_device();
  const auto peak = std::max_element(opened.begin(), opened.end());
  // A still scene's first frame makes and bakes what the others keep, so
  // past it the frames that open more are those the hidden view draws in.
  const std::uint32_t warmest =
      *std::max_element(opened.begin() + 1, opened.begin() + kFramesToSettle);
  const engine::renderer::DeviceDebugStats stats = dev->debug_stats();
  std::printf("frame_pass_budget_gpu_test: %s opened %u passes at most, on "
              "frame %td, of %u a frame may, and %u once settled; the scene's "
              "shadows and captures alone ask %u; the hidden view took %u of "
              "the %u it waits for\n",
              dev->name, *peak, peak - opened.begin(), dev->caps.maxFramePasses,
              settled, kPassesAsked, warmest - settled,
              PipelineWarmup::kPassesPerFlush);
  if (stats.peakFramePasses >= dev->caps.maxFramePasses) {
    std::fprintf(stderr, "FAIL: a frame reached the device's pass budget\n");
    return 12;
  }
  if (stats.peakFramePasses < kPassesAsked) {
    std::fprintf(stderr, "FAIL: no frame opened the passes the scene asks "
                         "for; it did not draw what this test describes\n");
    return 13;
  }
  if (warmest - settled > PipelineWarmup::kPassesPerFlush) {
    std::fprintf(stderr, "FAIL: the hidden view opens more passes than the "
                         "warm-up waits for\n");
    return 14;
  }
  return 0;
}

int run(engine::EnginePipeline &pipeline, World &world) noexcept {
  using engine::tests::checked;
  namespace core = engine::core;
  const engine::renderer::RenderDevice *dev = engine::renderer::render_device();
  if (dev->caps.maxFramePasses == 0U) {
    std::printf("SKIPPED: %s sets no frame pass budget\n", dev->name);
    return 0;
  }
  checked(core::cvar_set_bool("r_taa", true), "r_taa");
  checked(core::cvar_set_bool("r_ssao", true), "r_ssao");
  checked(core::cvar_set_bool("r_bloom", true), "r_bloom");
  checked(core::cvar_set_bool("r_auto_exposure", true), "r_auto_exposure");
  if (!add_geometry(world) || !add_lights(world) ||
      !add_captures_probe_and_particles(world) || !add_camera(world)) {
    return 10;
  }
  ErrorsLogged errors{};
  checked(core::log_register_sink(&keep_error, &errors), "log sink");
  std::vector<std::uint32_t> opened;
  engine::tests::detail::g_sceneView = &scene_view;
  bool ran = run_frames(pipeline, kFramesToSettle, &opened);
  const std::uint32_t settled = ran ? opened.back() : 0U;
  const bool warm = core::get_engine_stats().drawKindsSettled;
  // The Scene view's panel grows: its targets are made anew beside all the
  // others, before the frame gives the old ones back.
  g_sceneViewWidth *= 2;
  ran = ran && run_frames(pipeline, kFramesResized, &opened);
  engine::tests::detail::g_sceneView = nullptr;
  core::log_unregister_sink(&keep_error, &errors);
  if (!ran) {
    return 11;
  }
  if (const int failed = check_passes(opened, settled); failed != 0) {
    return failed;
  }
  if (errors.count != 0) {
    std::fprintf(stderr,
                 "FAIL: %d errors, the first \"%s\": the device "
                 "refused a part of the scene\n",
                 errors.count, errors.first.c_str());
    return 15;
  }
  if (!warm) {
    std::fprintf(stderr, "FAIL: the hidden view never drew every kind\n");
    return 16;
  }
  return 0;
}

} // namespace

/// Runs this executable or test program.
int main() {
  if (!engine::tests::enter_asset_root() || !write_project_files()) {
    std::fprintf(stderr, "FAIL: could not write the test assets\n");
    remove_project_files();
    return 1;
  }
  const int result =
      engine::tests::run_gpu_scene_test("frame_pass_budget_gpu_test", &run);
  remove_project_files();
  return result;
}
