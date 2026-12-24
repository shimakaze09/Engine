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
// A device that sets no budget, or no frame at all, is a stated skip.

#include "../gpu_scene_fixture.h"

#include "engine/renderer/scene_capture.h"
#include "engine/renderer/shadow_map.h"

#include <cstdio>
#include <filesystem>
#include <fstream>
#include <string>
#include <system_error>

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

/// The editor's Scene view, from the other side of the scene.
bool scene_view(engine::renderer::RenderViewDesc *outView) noexcept {
  outView->camera.position = Vec3(-12.0F, 8.0F, -10.0F);
  outView->camera.target = Vec3(0.0F, 0.0F, 0.0F);
  outView->width = 320;
  outView->height = 200;
  return true;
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
  engine::tests::detail::g_sceneView = &scene_view;
  if (!add_geometry(world) || !add_lights(world) ||
      !add_captures_probe_and_particles(world) || !add_camera(world)) {
    engine::tests::detail::g_sceneView = nullptr;
    return 10;
  }
  // The frames run one at a time so the one that opened the most passes
  // can be named; the device reports a frame's count once it is submitted.
  int peakFrame = -1;
  std::uint32_t peakSeen = 0U;
  bool ran = true;
  for (int frame = 0; ran && (frame < 30); ++frame) {
    ran = pipeline.execute_frame();
    const std::uint32_t passes = dev->debug_stats().framePasses;
    if (passes > peakSeen) {
      peakSeen = passes;
      peakFrame = frame;
    }
    std::printf("frame %d: %u passes\n", frame, passes);
  }
  engine::tests::detail::g_sceneView = nullptr;
  if (!ran) {
    return 11;
  }
  std::printf("frame_pass_budget_gpu_test: the most passes, %u, were on "
              "frame %d of the scene\n",
              peakSeen, peakFrame);
  const engine::renderer::DeviceDebugStats stats = dev->debug_stats();
  // Each of the scene's shadow maps and captures opens at least one pass:
  // a cascade per view that shows it, a spot map, a point light's six
  // faces, a capture.
  constexpr std::size_t kShownViews = 2U;
  const std::uint32_t asked = static_cast<std::uint32_t>(
      (engine::renderer::kShadowCascadeCount * kShownViews) +
      engine::renderer::kMaxSpotShadowLights +
      (engine::renderer::kMaxPointShadowLights * 6U) +
      engine::renderer::kMaxSceneCaptures);
  std::printf("frame_pass_budget_gpu_test: %s opened %u passes on the last "
              "frame, %u at most, of %u a frame may; the scene's shadows "
              "and captures alone ask %u\n",
              dev->name, stats.framePasses, stats.peakFramePasses,
              dev->caps.maxFramePasses, asked);
  if (stats.peakFramePasses >= dev->caps.maxFramePasses) {
    std::fprintf(stderr, "FAIL: a frame reached the device's pass budget\n");
    return 12;
  }
  if (stats.peakFramePasses < asked) {
    std::fprintf(stderr, "FAIL: no frame opened the passes the scene asks "
                         "for; it did not draw what this test describes\n");
    return 13;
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
