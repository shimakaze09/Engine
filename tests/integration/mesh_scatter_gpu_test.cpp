// Verifies on a real render device that a Mesh Scatter draws its instances
// (#1260): red cubes scattered over a white floor seen from straight
// above cover part of the frame, and no pixel is red with the count at 0.
// A second scatter with another seed covers a different set of pixels,
// and the same seed again covers the same ones.
//
// Where the device draws GPU instance sets (renderer_draws_instance_sets),
// the scatter drawn as a set, culled and drawn indirectly through the
// camera's list of the instances it kept (wider than the view, so the list
// holds some of them), covers exactly the pixels the same scatter drawn as
// draw commands covers
// (r_instance_sets off), and every other pixel matches within one shadow
// filter tap, the set's shadows cast into the directional cascades by the
// set itself, and the frame counts one set draw and a shadow set draw per
// cascade; then the same with a spot and a point light casting too, the
// set drawn into the spot map and each of the point light's six faces. And a
// scatter of 100,000 instances, far past the 2,048 draw commands draw, covers
// more of the floor as a set than as commands, and a scene capture looking
// into it draws the set too, through its own cull. Then, with the World's
// scatters filled to kMaxInstanceSets, every one draws as a set: the device
// holds the buffers of as many sets as render prep may hand it, and logs no
// error over frames of more than a thousand draws. A device without sets is
// a stated skip of those checks.

#include "../gpu_scene_fixture.h"

#include "engine/content/asset_identity.h"
#include "engine/core/cvar.h"
#include "engine/core/logging.h"
#include "engine/renderer/instance_set.h"
#include "engine/renderer/reflection_probes.h"
#include "engine/renderer/renderer_frame_stats.h"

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
using engine::tests::CapturedFrame;

constexpr const char *kRedPath = "assets/materials/scatter_red.mat";
constexpr const char *kRedGuid = "4c5d6e7f-8091-42a3-b4c5-d6e7f8091a2b";

bool write_material() {
  std::error_code ec{};
  std::filesystem::create_directories("assets/materials", ec);
  std::ofstream meta(std::string(kRedPath) + ".meta",
                     std::ios::binary | std::ios::trunc);
  meta << "{\"schemaVersion\": 1, \"guid\": \"" << kRedGuid << "\"}\n";
  meta.close();
  std::ofstream material(kRedPath, std::ios::binary | std::ios::trunc);
  material << "{\"version\":4,\"shadingModel\":\"pbr\",\"albedo\":[1,0,0],"
              "\"metallic\":0,\"roughness\":1}";
  material.close();
  return !ec && !meta.fail() && !material.fail();
}

void remove_material() {
  std::error_code ec{};
  std::filesystem::remove(kRedPath, ec);
  std::filesystem::remove(std::string(kRedPath) + ".meta", ec);
}

/// One bit per pixel: red clearly above green, as the lit red cubes are
/// and the white floor is not.
std::vector<bool> red_pixels(const CapturedFrame &frame) {
  std::vector<bool> red(static_cast<std::size_t>(frame.width) * frame.height);
  for (std::uint32_t y = 0U; y < frame.height; ++y) {
    for (std::uint32_t x = 0U; x < frame.width; ++x) {
      // CapturedFrame channels are blue, green, red.
      red[(static_cast<std::size_t>(y) * frame.width) + x] =
          frame.channel(x, y, 2U) > (frame.channel(x, y, 1U) + 48.0);
    }
  }
  return red;
}

std::size_t count_set(const std::vector<bool> &bits) noexcept {
  std::size_t count = 0U;
  for (const bool bit : bits) {
    count += bit ? 1U : 0U;
  }
  return count;
}

/// The red pixels of the next settled frame; empty when the device returned
/// no readback.
std::vector<bool> read_red(engine::EnginePipeline &pipeline, const char *name) {
  CapturedFrame frame{};
  if (!engine::tests::settle_frames(pipeline, 12) ||
      !engine::tests::capture_presented_frame(pipeline, name, &frame)) {
    return {};
  }
  std::vector<bool> red = red_pixels(frame);
  std::printf("%s: %zu red pixels\n", name, count_set(red));
  return red;
}

/// The white floor, the sun and the camera straight above, then the
/// scatter of small red cubes over the floor; the scatter's entity.
Entity build_scene(World &world) {
  using engine::math::Vec3;
  engine::runtime::Transform floorTransform{};
  floorTransform.position = Vec3(0.0F, -0.05F, 0.0F);
  floorTransform.scale = Vec3(12.0F, 0.1F, 12.0F);
  const Entity floor = world.create_scene_object(floorTransform);
  engine::runtime::MeshComponent floorMesh{};
  floorMesh.meshAssetId =
      engine::content::make_asset_id_from_path("builtin://cube");
  const Entity sun = world.create_scene_object();
  engine::runtime::LightComponent light{};
  light.direction = Vec3(0.2F, -1.0F, 0.1F);
  light.intensity = 2.0F;
  const Entity scatterEntity = world.create_scene_object();
  engine::runtime::MeshScatterComponent scatter{};
  scatter.meshAssetId = floorMesh.meshAssetId;
  scatter.materialAssetId = engine::content::make_asset_id_from_path(kRedPath);
  scatter.count = 300U;
  scatter.size = Vec3(10.0F, 0.0F, 10.0F);
  scatter.minScale = 0.15F;
  scatter.maxScale = 0.3F;
  if ((floor == kInvalidEntity) || (sun == kInvalidEntity) ||
      (scatterEntity == kInvalidEntity) ||
      !world.add_mesh_component(floor, floorMesh) ||
      !world.add_light_component(sun, light) ||
      !world.add_mesh_scatter(scatterEntity, scatter) ||
      !engine::tests::look_from(world, Vec3(0.0F, 14.0F, 0.01F),
                                Vec3(0.0F, 0.0F, 0.0F))) {
    return kInvalidEntity;
  }
  return scatterEntity;
}

/// The frame read with r_instance_sets set to `sets`, and the set draws it
/// counted: the camera's, and in `shadowDraws` when given the cascades'.
std::vector<bool> read_with_sets(engine::EnginePipeline &pipeline, bool sets,
                                 const char *name, CapturedFrame *frame,
                                 std::uint32_t *setDraws,
                                 std::uint32_t *shadowDraws = nullptr) {
  engine::tests::checked(engine::core::cvar_set_bool("r_instance_sets", sets),
                         "r_instance_sets");
  if (!engine::tests::settle_frames(pipeline, 12) ||
      !engine::tests::capture_presented_frame(pipeline, name, frame)) {
    return {};
  }
  const engine::renderer::RendererFrameStats stats =
      engine::renderer::renderer_get_last_frame_stats();
  *setDraws = stats.instanceSetDraws;
  if (shadowDraws != nullptr) {
    *shadowDraws = stats.instanceSetShadowDraws;
  }
  std::vector<bool> red = red_pixels(*frame);
  std::printf("%s: %zu red pixels, %u set draws\n", name, count_set(red),
              *setDraws);
  return red;
}

/// One of the 3x3 shadow filter's nine taps of an 8-bit channel. A set's
/// cascade depth is lightVP * (model * p) on the device where a draw
/// command's is (lightVP * model) * p from the CPU, so a caster's edge may
/// round into the neighbouring shadow-map texel, which moves one tap.
constexpr int kShadowTapDelta = (255 + 8) / 9;

/// The pixels such a texel may move: shadow outlines only. A caster
/// missing from the cascades, or misplaced, changes its whole shadow,
/// thousands of pixels in this frame.
constexpr std::size_t kMaxShadowEdgePixels = 256U;

/// Pixels whose colour differs between `a` and `b` by more than `delta` in
/// a channel; every pixel when their sizes differ.
std::size_t differing_pixels(const CapturedFrame &a, const CapturedFrame &b,
                             int delta = 0) noexcept {
  if ((a.width != b.width) || (a.height != b.height)) {
    return static_cast<std::size_t>(a.width) * a.height;
  }
  std::size_t differ = 0U;
  for (std::uint32_t y = 0U; y < a.height; ++y) {
    for (std::uint32_t x = 0U; x < a.width; ++x) {
      bool same = true;
      for (std::uint32_t c = 0U; c < 3U; ++c) {
        const int d = a.channel(x, y, c) - b.channel(x, y, c);
        same = same && (d <= delta) && (d >= -delta);
      }
      if (!same && (differ < 4U)) {
        // Where and how they differ, for a failure on another device.
        std::printf("  differs at (%u, %u): %d %d %d against %d %d "
                    "%d\n",
                    x, y, a.channel(x, y, 2U), a.channel(x, y, 1U),
                    a.channel(x, y, 0U), b.channel(x, y, 2U),
                    b.channel(x, y, 1U), b.channel(x, y, 0U));
      }
      differ += same ? 0U : 1U;
    }
  }
  return differ;
}

/// The directional light's four cascades, each drawing the set once.
constexpr std::uint32_t kShadowCascadeViews = 4U;

/// Reads the scatter as draw commands, then as a set, and requires the set
/// to draw as the commands do: the same pixels red, every other pixel
/// within one shadow tap and at most kMaxShadowEdgePixels of them off at
/// all, one camera set draw, and `shadowViews` shadow set draws, one per
/// shadow map the set casts into. Returns 0, or `code`.
int compare_set_with_commands(engine::EnginePipeline &pipeline,
                              const char *label, std::uint32_t shadowViews,
                              int code) {
  CapturedFrame commands{};
  CapturedFrame sets{};
  std::uint32_t commandSetDraws = 0U;
  std::uint32_t setDraws = 0U;
  std::uint32_t shadowDraws = 0U;
  const std::vector<bool> asCommands = read_with_sets(
      pipeline, false, "scatter_commands.tga", &commands, &commandSetDraws);
  const std::vector<bool> asSets = read_with_sets(
      pipeline, true, "scatter_sets.tga", &sets, &setDraws, &shadowDraws);
  const std::size_t edges = differing_pixels(commands, sets);
  const std::size_t differ = differing_pixels(commands, sets, kShadowTapDelta);
  std::printf("%s: the set and the commands differ in %zu pixels, %zu past "
              "one shadow tap; %u shadow set draws\n",
              label, edges, differ, shadowDraws);
  if (asCommands.empty() || asSets.empty() || (asCommands != asSets) ||
      (commandSetDraws != 0U) || (setDraws != 1U) ||
      (shadowDraws != shadowViews) || (edges > kMaxShadowEdgePixels) ||
      (differ != 0U)) {
    std::fprintf(stderr,
                 "FAIL: under the %s, the set does not draw as the "
                 "commands do\n",
                 label);
    return code;
  }
  return 0;
}

/// Adds a shadow-casting point light and spot light over the scatter and
/// compares the set with its commands: the set also casts into the spot
/// map and the point light's six faces. The lights are removed after.
int check_local_shadows(engine::EnginePipeline &pipeline, World &world) {
  engine::runtime::Transform at{};
  at.position = engine::math::Vec3(2.0F, 4.0F, 1.0F);
  const Entity bulb = world.create_scene_object(at);
  at.position = engine::math::Vec3(-2.0F, 6.0F, -1.0F);
  const Entity lamp = world.create_scene_object(at);
  engine::runtime::PointLightComponent point{};
  point.intensity = 4.0F;
  point.radius = 8.0F;
  point.castShadow = true;
  engine::runtime::SpotLightComponent spot{};
  spot.direction = engine::math::Vec3(0.0F, -1.0F, 0.0F);
  spot.intensity = 6.0F;
  spot.radius = 10.0F;
  spot.innerConeAngle = 0.6F;
  spot.outerConeAngle = 0.8F;
  spot.castShadow = true;
  if ((bulb == kInvalidEntity) || (lamp == kInvalidEntity) ||
      !world.add_point_light_component(bulb, point) ||
      !world.add_spot_light_component(lamp, spot)) {
    return 62;
  }
  const int result =
      compare_set_with_commands(pipeline, "sun, spot and point lights",
                                kShadowCascadeViews + 1U + 6U, 63);
  const bool removed = world.destroy_entity(bulb) && world.destroy_entity(lamp);
  return (removed || (result != 0)) ? result : 64;
}

/// The set path against the command path, then 100,000 instances.
int check_instance_sets(engine::EnginePipeline &pipeline, World &world,
                        Entity entity,
                        engine::runtime::MeshScatterComponent &scatter) {
  if (!engine::renderer::renderer_draws_instance_sets()) {
    std::printf("SKIPPED: the device draws no GPU instance sets\n");
    return 0;
  }
  // The two paths draw in different orders, so a pixel where two
  // surfaces meet at one depth goes to whichever draws first. Lifted off
  // the floor and unturned, the cubes meet the floor nowhere and each
  // other only in faces of one normal, which shade alike.
  engine::runtime::Transform lifted{};
  lifted.position = engine::math::Vec3(0.0F, 1.0F, 0.0F);
  if (!world.add_transform(entity, lifted)) {
    return 61;
  }
  scatter.randomYaw = false;
  // Wider than the camera sees, so the camera's list holds only some of
  // the instances, and a draw that fetched instances by anything but the
  // list would place them elsewhere.
  scatter.size = engine::math::Vec3(30.0F, 0.0F, 30.0F);
  // Every frame redraws its shadow maps, so the captured one counts the
  // set's shadow draws rather than reusing a cached map.
  engine::tests::checked(engine::core::cvar_set_bool("r_shadow_cache", false),
                         "r_shadow_cache");
  if (const int sun =
          compare_set_with_commands(pipeline, "sun", kShadowCascadeViews, 60);
      sun != 0) {
    return sun;
  }
  if (const int local = check_local_shadows(pipeline, world); local != 0) {
    return local;
  }
  // The forward path draws the set too, after its opaque runs, with the
  // same lights and shadows (#1260).
  engine::tests::checked(engine::core::cvar_set_bool("r_deferred", false),
                         "r_deferred");
  const int forward = compare_set_with_commands(pipeline, "sun, forward path",
                                                kShadowCascadeViews, 66);
  engine::tests::checked(engine::core::cvar_set_bool("r_deferred", true),
                         "r_deferred");
  if (forward != 0) {
    return forward;
  }
  engine::tests::checked(engine::core::cvar_set_bool("r_shadow_cache", true),
                         "r_shadow_cache");
  // The cap check counts covered pixels only. Without casting, 100,000
  // instances do not add four cascade rasterizations per frame, which a
  // software device (WARP) spends minutes and gigabytes on.
  scatter.castShadows = false;
  CapturedFrame commands{};
  CapturedFrame sets{};
  std::uint32_t setDraws = 0U;
  scatter.count = 100000U;
  scatter.minScale = 0.02F;
  scatter.maxScale = 0.04F;
  const std::vector<bool> manyCommands = read_with_sets(
      pipeline, false, "scatter_many_commands.tga", &commands, &setDraws);
  const std::vector<bool> manySets =
      read_with_sets(pipeline, true, "scatter_many_sets.tga", &sets, &setDraws);
  if (count_set(manySets) <= (count_set(manyCommands) * 2U)) {
    std::fprintf(stderr, "FAIL: the set did not draw past the commands' cap\n");
    return 70;
  }
  return 0;
}

/// The red over green of the middle of `frame`, where the panel showing
/// the capture sits.
double panel_red(const CapturedFrame &frame) noexcept {
  const std::uint32_t x0 = (frame.width * 9U) / 20U;
  const std::uint32_t x1 = (frame.width * 11U) / 20U;
  const std::uint32_t y0 = (frame.height * 9U) / 20U;
  const std::uint32_t y1 = (frame.height * 11U) / 20U;
  return engine::tests::mean_channel(frame, 2U, x0, y0, x1, y1) -
         engine::tests::mean_channel(frame, 1U, x0, y0, x1, y1);
}

/// A scene capture looking almost straight down into a dense scatter of
/// 100,000 cubes from two metres above them, shown on a panel between it
/// and the camera (#1260). The capture's two metres square holds some 500
/// of the instances, which cover nearly all of it, but on average 11 of
/// the first kMeshScatterCpuInstances, the most the draw commands carry,
/// which leave most of it on the white floor. The panel shows a single
/// texel of the capture (the built-in meshes carry no texture
/// coordinates), red with this seed only when the capture drew the set;
/// and the set draws twice a frame, once for the camera and once for the
/// capture.
int check_capture_sets(engine::EnginePipeline &pipeline, World &world,
                       engine::runtime::MeshScatterComponent &scatter) {
  scatter.count = 100000U;
  scatter.minScale = 0.15F;
  scatter.maxScale = 0.2F;
  scatter.castShadows = false;
  engine::runtime::Transform captureTransform{};
  captureTransform.position = engine::math::Vec3(0.0F, 3.0F, 0.0F);
  // Short of straight down, where its up vector would be its forward.
  captureTransform.rotation = engine::math::from_axis_angle(
      engine::math::Vec3(1.0F, 0.0F, 0.0F), -1.5F);
  const Entity capture = world.create_scene_object(captureTransform);
  engine::runtime::Transform panelTransform{};
  panelTransform.position = engine::math::Vec3(0.0F, 5.0F, 0.0F);
  panelTransform.scale = engine::math::Vec3(3.0F, 0.2F, 3.0F);
  const Entity panel = world.create_scene_object(panelTransform);
  engine::runtime::MeshComponent panelMesh{};
  panelMesh.meshAssetId =
      engine::content::make_asset_id_from_path("builtin://cube");
  if ((capture == kInvalidEntity) || (panel == kInvalidEntity) ||
      !world.add_scene_capture_component(
          capture, engine::runtime::SceneCaptureComponent{})) {
    return 80;
  }
  panelMesh.sceneCaptureSourceId = world.persistent_id(capture);
  if (!world.add_mesh_component(panel, panelMesh)) {
    return 81;
  }
  CapturedFrame commands{};
  CapturedFrame sets{};
  std::uint32_t commandDraws = 0U;
  std::uint32_t setDraws = 0U;
  static_cast<void>(read_with_sets(pipeline, false,
                                   "scatter_capture_commands.tga", &commands,
                                   &commandDraws));
  static_cast<void>(read_with_sets(pipeline, true, "scatter_capture_sets.tga",
                                   &sets, &setDraws));
  const double commandRed = panel_red(commands);
  const double setRed = panel_red(sets);
  std::printf("scatter capture: panel red over green %.1f with commands, "
              "%.1f with the set; %u set draws\n",
              commandRed, setRed, setDraws);
  const bool removed =
      world.destroy_entity(panel) && world.destroy_entity(capture);
  // The red cubes read some hundred levels of red over green and the white
  // floor none; 48 is the red_pixels threshold.
  if ((setRed < 48.0) || (commandRed >= 48.0)) {
    std::fprintf(stderr, "FAIL: the capture did not draw the set\n");
    return 82;
  }
  if (setDraws != 2U) {
    std::fprintf(stderr,
                 "FAIL: %u set draws, not the camera's and the "
                 "capture's\n",
                 setDraws);
    return 83;
  }
  return removed ? 0 : 84;
}

/// The red over green of the lower half of the mirror sphere, in the
/// middle of `frame` below its centre.
double mirror_lower_red(const CapturedFrame &frame) noexcept {
  const std::uint32_t x0 = (frame.width * 9U) / 20U;
  const std::uint32_t x1 = (frame.width * 11U) / 20U;
  const std::uint32_t y0 = (frame.height * 13U) / 20U;
  const std::uint32_t y1 = (frame.height * 15U) / 20U;
  return engine::tests::mean_channel(frame, 2U, x0, y0, x1, y1) -
         engine::tests::mean_channel(frame, 1U, x0, y0, x1, y1);
}

/// The frame with r_instance_sets at `sets` once the reflection probe has
/// baked again for it.
bool read_probe_frame(engine::EnginePipeline &pipeline, bool sets,
                      const char *name, CapturedFrame *frame) {
  engine::tests::checked(engine::core::cvar_set_bool("r_instance_sets", sets),
                         "r_instance_sets");
  if (!engine::tests::settle_frames(pipeline, 4)) {
    return false;
  }
  engine::renderer::request_reflection_probe_bake();
  return engine::tests::settle_frames(pipeline, 12) &&
         engine::tests::capture_presented_frame(pipeline, name, frame);
}

/// A mirror sphere over the dense scatter, seen from the side, lit by a
/// reflection probe beside it (#1260): its lower half reflects the floor
/// the probe captured. The 100,000 cubes cover that floor nearly whole,
/// but the first kMeshScatterCpuInstances, the most the draw commands
/// carry, leave it white, so the lower half reads red only where the
/// probe culled and drew the set itself.
int check_probe_sets(engine::EnginePipeline &pipeline, World &world) {
  engine::runtime::Transform sphereTransform{};
  sphereTransform.position = engine::math::Vec3(0.0F, 4.0F, 0.0F);
  sphereTransform.scale = engine::math::Vec3(4.0F, 4.0F, 4.0F);
  const Entity sphere = world.create_scene_object(sphereTransform);
  engine::runtime::MeshComponent mirror{};
  mirror.meshAssetId =
      engine::content::make_asset_id_from_path("builtin://sphere");
  mirror.albedo = engine::math::Vec3(1.0F, 1.0F, 1.0F);
  mirror.metallic = 1.0F;
  mirror.roughness = 0.05F;
  engine::runtime::Transform probeTransform{};
  probeTransform.position = engine::math::Vec3(0.0F, 4.0F, 4.0F);
  const Entity probeEntity = world.create_scene_object(probeTransform);
  engine::runtime::ReflectionProbeComponent probe{};
  probe.boxExtents = engine::math::Vec3(12.0F, 12.0F, 12.0F);
  probe.radius = 30.0F;
  // A camera of its own over the scatter's, looking at the sphere.
  engine::runtime::Transform eyeTransform{};
  eyeTransform.position = engine::math::Vec3(0.0F, 4.0F, 9.0F);
  const Entity eye = world.create_scene_object(eyeTransform);
  engine::runtime::CameraComponent camera{};
  camera.blendSpeed = 1000.0F;
  camera.nearPlane = 0.1F;
  camera.farPlane = 200.0F;
  camera.priority = 20.0F;
  if ((sphere == kInvalidEntity) || (probeEntity == kInvalidEntity) ||
      (eye == kInvalidEntity) || !world.add_mesh_component(sphere, mirror) ||
      !world.add_reflection_probe_component(probeEntity, probe) ||
      !world.add_camera_component(eye, camera)) {
    return 90;
  }
  CapturedFrame commands{};
  CapturedFrame sets{};
  const bool read =
      read_probe_frame(pipeline, false, "scatter_probe_commands.tga",
                       &commands) &&
      read_probe_frame(pipeline, true, "scatter_probe_sets.tga", &sets);
  const double commandRed = mirror_lower_red(commands);
  const double setRed = mirror_lower_red(sets);
  std::printf("scatter probe: mirror's lower half red over green %.1f with "
              "commands, %.1f with the set\n",
              commandRed, setRed);
  const bool removed = world.destroy_entity(sphere) &&
                       world.destroy_entity(probeEntity) &&
                       world.destroy_entity(eye);
  if (!read) {
    return 91;
  }
  // A reflected floor of red cubes reads tens of levels of red over green;
  // a white one about none. Thirty-two separates them.
  if (setRed < commandRed + 32.0) {
    std::fprintf(stderr, "FAIL: the probe did not draw the set\n");
    return 92;
  }
  return removed ? 0 : 93;
}

void count_errors(engine::core::LogLevel level, const char *, const char *,
                  void *count) noexcept {
  if (level >= engine::core::LogLevel::Error) {
    ++*static_cast<int *>(count);
  }
}

/// Fills the World's scatters to kMaxInstanceSets, each a few instances,
/// and requires every one drawn as a set: the device holds the buffers of
/// as many sets as render prep may hand it. Their shadows make each frame a
/// long one, which must log no error.
int check_set_capacity(engine::EnginePipeline &pipeline, World &world,
                       const engine::runtime::MeshScatterComponent &first) {
  engine::runtime::MeshScatterComponent small = first;
  small.count = 4U;
  small.castShadows = true;
  for (std::size_t i = 1U; i < engine::renderer::kMaxInstanceSets; ++i) {
    small.seed = static_cast<std::uint32_t>(i + 1U);
    const Entity extra = world.create_scene_object();
    if ((extra == kInvalidEntity) || !world.add_mesh_scatter(extra, small)) {
      std::fprintf(stderr, "FAIL: could not add scatter %zu\n", i);
      return 80;
    }
  }
  int errors = 0;
  if (!engine::core::log_register_sink(&count_errors, &errors)) {
    return 82;
  }
  CapturedFrame frame{};
  std::uint32_t setDraws = 0U;
  std::uint32_t shadowDraws = 0U;
  const std::vector<bool> red = read_with_sets(
      pipeline, true, "scatter_capacity.tga", &frame, &setDraws, &shadowDraws);
  engine::core::log_unregister_sink(&count_errors, &errors);
  std::printf("%zu scatters: %u set draws, %u cascade set draws\n",
              engine::renderer::kMaxInstanceSets, setDraws, shadowDraws);
  if (red.empty() || (setDraws != engine::renderer::kMaxInstanceSets)) {
    std::fprintf(stderr, "FAIL: the device drew %u of %zu sets\n", setDraws,
                 engine::renderer::kMaxInstanceSets);
    return 81;
  }
  if (errors != 0) {
    std::fprintf(stderr, "FAIL: %d errors were logged over those frames\n",
                 errors);
    return 83;
  }
  return 0;
}

int run(engine::EnginePipeline &pipeline, World &world) noexcept {
  const Entity entity = build_scene(world);
  if (entity == kInvalidEntity) {
    return 10;
  }
  const std::vector<bool> first = read_red(pipeline, "scatter_seed1.tga");
  if (first.empty()) {
    std::printf("SKIPPED: the device returned no back-buffer readback\n");
    return 0;
  }
  engine::runtime::MeshScatterComponent *scatter =
      world.get_mesh_scatter_ptr(entity);
  if (scatter == nullptr) {
    return 11;
  }
  scatter->seed = 2U;
  const std::vector<bool> second = read_red(pipeline, "scatter_seed2.tga");
  scatter->seed = 1U;
  const std::vector<bool> again = read_red(pipeline, "scatter_seed1b.tga");
  scatter->count = 0U;
  const std::vector<bool> none = read_red(pipeline, "scatter_none.tga");
  const std::size_t drawn = count_set(first);
  if ((drawn < 500U) || (drawn > (first.size() / 2U))) {
    std::fprintf(stderr, "FAIL: the scatter covers %zu pixels\n", drawn);
    return 20;
  }
  if ((second == first) || (count_set(second) < 500U)) {
    std::fprintf(stderr, "FAIL: another seed drew the same instances\n");
    return 30;
  }
  if (again != first) {
    std::fprintf(stderr, "FAIL: the same seed drew different instances\n");
    return 40;
  }
  if (count_set(none) != 0U) {
    std::fprintf(stderr, "FAIL: a scatter of no instances drew some\n");
    return 50;
  }
  scatter->count = 300U;
  if (const int result = check_instance_sets(pipeline, world, entity, *scatter);
      (result != 0) || !engine::renderer::renderer_draws_instance_sets()) {
    return result;
  }
  if (const int result = check_capture_sets(pipeline, world, *scatter);
      result != 0) {
    return result;
  }
  if (const int result = check_probe_sets(pipeline, world); result != 0) {
    return result;
  }
  scatter->count = 4U;
  return check_set_capacity(pipeline, world, *scatter);
}

} // namespace

int main() {
  if (!engine::tests::enter_asset_root() || !write_material()) {
    std::fprintf(stderr, "FAIL: could not write the test material\n");
    remove_material();
    return 1;
  }
  const int result =
      engine::tests::run_gpu_scene_test("mesh_scatter_gpu_test", &run);
  remove_material();
  return result;
}
