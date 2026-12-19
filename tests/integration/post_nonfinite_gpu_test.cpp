// Verifies on a real render device that a pixel past the half-float
// range stays that one pixel through post-processing at every window size
// and render scale (#1592). The scene colour is a half-float target, and
// a device may store a value past its range as Inf; a tonemap or a bloom
// threshold reading that Inf divides it by itself, gets NaN, and the
// display write turns NaN into black, so before the guard the brightest
// thing on screen drew black and bloom spread black blocks across the
// frame.
//
// A small cube is drawn black, then with an emission of 1e30, far past
// the half-float maximum, beside a control cube that glows at 1. Bloom
// and the tonemap only add light, so with the exposure fixed the hot
// frame must be at least as bright as the black one in every channel of
// every pixel, and the hot cube itself must read white. At two window
// sizes the checks run at render scales 1, 0.5 and 0.25, at 1 and 0.5
// with temporal AA, and at 1 with auto exposure, whose average a
// non-finite pixel would otherwise turn the whole frame black with.

#include "../gpu_scene_fixture.h"

#include "engine/content/asset_identity.h"
#include "engine/core/platform.h"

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
using engine::tests::checked;

constexpr const char *kBlackPath = "assets/materials/post_nonfinite_black.mat";
constexpr const char *kControlPath =
    "assets/materials/post_nonfinite_control.mat";
constexpr const char *kHotPath = "assets/materials/post_nonfinite_hot.mat";
constexpr const char *kBlackGuid = "0b6f3f8e-5c1d-4a57-9e2b-6c1f0f3a7d21";
constexpr const char *kControlGuid = "4e0a9d6c-2f7b-4c3e-8a15-93d2b7e4c086";
constexpr const char *kHotGuid = "c37d5e1a-8b94-4f60-a2c8-1e5f7b3d9a42";

/// How far temporal AA may leave a pixel of the hot frame below the black
/// one. The two captures land on different steps of the jitter sequence,
/// so a converged edge differs between them by a few levels (at most 4
/// measured on a GTX 980, Vulkan); twice that still sits far below what a
/// non-finite sample does, which zeroes the channel.
constexpr int kTaaJitterLevels = 8;

/// How far auto exposure may dim the control cube once the hot cube is
/// lit, as a share of its level beside the black cube. The hot cube covers
/// under 1% of the frame, so it moves the exposure's log average by a
/// small step (the control drops 2 to 5 levels of about 190 on a GTX 980);
/// a non-finite average instead takes the exposure, and the control, to 0.
constexpr double kExposureKeep = 0.5;

/// What a hot-cube pixel must reach in every channel: white, short of 255
/// only by the display encoding's rounding.
constexpr int kWhite = 250;

bool write_text(const std::string &path, const std::string &text) {
  std::ofstream file(path, std::ios::binary | std::ios::trunc);
  file << text;
  file.close();
  return !file.fail();
}

std::string meta(const char *guid) {
  return std::string("{\"schemaVersion\": 1, \"guid\": \"") + guid + "\"}\n";
}

std::string material(const char *emission) {
  return std::string("{\"version\":4,\"shadingModel\":\"pbr\","
                     "\"albedo\":[0,0,0],\"metallic\":0,\"roughness\":1,"
                     "\"emissive\":[") +
         emission + "," + emission + "," + emission + "]}";
}

constexpr const char *kPaths[] = {kBlackPath, kControlPath, kHotPath};

bool write_project_files() {
  std::error_code ec{};
  std::filesystem::create_directories("assets/materials", ec);
  return !ec && write_text(std::string(kBlackPath) + ".meta", meta(kBlackGuid)) &&
         write_text(std::string(kControlPath) + ".meta", meta(kControlGuid)) &&
         write_text(std::string(kHotPath) + ".meta", meta(kHotGuid)) &&
         write_text(kBlackPath, material("0")) &&
         write_text(kControlPath, material("1")) &&
         write_text(kHotPath, material("1e30"));
}

void remove_project_files() {
  std::error_code ec{};
  for (const char *path : kPaths) {
    std::filesystem::remove(path, ec);
    std::filesystem::remove(std::string(path) + ".meta", ec);
  }
}

Entity add_cube(World &world, const engine::math::Vec3 &position, float scale,
                const char *materialPath) {
  engine::runtime::Transform transform{};
  transform.position = position;
  transform.scale = engine::math::Vec3(scale, scale, scale);
  const Entity cube = world.create_scene_object(transform);
  engine::runtime::MeshComponent mesh{};
  mesh.meshAssetId = engine::content::make_asset_id_from_path("builtin://cube");
  mesh.materialAssetId = engine::content::make_asset_id_from_path(materialPath);
  return ((cube != kInvalidEntity) && world.add_mesh_component(cube, mesh))
             ? cube
             : kInvalidEntity;
}

bool set_material(World &world, Entity cube, const char *materialPath) {
  engine::runtime::MeshComponent *mesh = world.get_mesh_component_ptr(cube);
  if (mesh == nullptr) {
    return false;
  }
  mesh->materialAssetId = engine::content::make_asset_id_from_path(materialPath);
  return true;
}

/// One configuration the frames are compared under.
struct Setup final {
  const char *name = "";
  float renderScale = 1.0F;
  bool taa = false;
  bool autoExposure = false;
};

/// The black and hot frames of one setup.
struct FramePair final {
  CapturedFrame black{};
  CapturedFrame hot{};
};

/// Renders the scene with the hot cube in `materialPath` until the
/// post-processing has settled, then captures it. Temporal AA and auto
/// exposure converge over frames, so both frames of a pair are taken
/// after the same number.
bool capture_with(engine::EnginePipeline &pipeline, World &world, Entity hot,
                  const char *materialPath, const char *path,
                  CapturedFrame *out) noexcept {
  return set_material(world, hot, materialPath) &&
         engine::tests::settle_frames(pipeline, 60) &&
         engine::tests::capture_presented_frame(pipeline, path, out);
}

bool capture_pair(engine::EnginePipeline &pipeline, World &world, Entity hot,
                  const Setup &setup, FramePair *out) noexcept {
  checked(engine::core::cvar_set_float("r_render_scale", setup.renderScale),
          "r_render_scale");
  checked(engine::core::cvar_set_bool("r_taa", setup.taa), "r_taa");
  checked(engine::core::cvar_set_bool("r_auto_exposure", setup.autoExposure),
          "r_auto_exposure");
  std::string black = std::string("post_nonfinite_") + setup.name + "_black.tga";
  std::string bright = std::string("post_nonfinite_") + setup.name + "_hot.tga";
  return capture_with(pipeline, world, hot, kBlackPath, black.c_str(),
                      &out->black) &&
         capture_with(pipeline, world, hot, kHotPath, bright.c_str(),
                      &out->hot) &&
         (out->black.width == out->hot.width) &&
         (out->black.height == out->hot.height);
}

/// The mean of a block's channels, in 8-bit levels.
double block_level(const CapturedFrame &frame, std::uint32_t cx,
                   std::uint32_t cy, std::uint32_t r) noexcept {
  double sum = 0.0;
  int count = 0;
  for (std::uint32_t y = cy - r; y <= cy + r; ++y) {
    for (std::uint32_t x = cx - r; x <= cx + r; ++x) {
      for (std::uint32_t c = 0U; c < 3U; ++c) {
        sum += frame.channel(x, y, c);
        ++count;
      }
    }
  }
  return sum / static_cast<double>(count);
}

/// Whether every channel of the hot cube's centre reads white.
bool hot_cube_is_white(const CapturedFrame &frame) noexcept {
  const std::uint32_t cx = (frame.width * 2U) / 3U;
  const std::uint32_t cy = frame.height / 2U;
  for (std::uint32_t c = 0U; c < 3U; ++c) {
    if (frame.channel(cx, cy, c) < kWhite) {
      return false;
    }
  }
  return true;
}

/// How many pixels the hot frame draws darker than the black one, by more
/// than an allowance, in some channel, and by how much at most.
struct Darkening final {
  std::uint32_t pixels = 0U;
  int deepest = 0;
};

Darkening darkening(const FramePair &pair, int allowed) noexcept {
  Darkening out{};
  for (std::uint32_t y = 0U; y < pair.hot.height; ++y) {
    for (std::uint32_t x = 0U; x < pair.hot.width; ++x) {
      int drop = 0;
      for (std::uint32_t c = 0U; c < 3U; ++c) {
        const int lost = static_cast<int>(pair.black.channel(x, y, c)) -
                         static_cast<int>(pair.hot.channel(x, y, c));
        drop = (lost > drop) ? lost : drop;
      }
      if (drop > allowed) {
        ++out.pixels;
        out.deepest = (drop > out.deepest) ? drop : out.deepest;
      }
    }
  }
  return out;
}

/// Runs one setup's checks; 0 when they hold, else the failure's code.
int check_setup(engine::EnginePipeline &pipeline, World &world, Entity hot,
                const Setup &setup) noexcept {
  FramePair pair{};
  if (!capture_pair(pipeline, world, hot, setup, &pair)) {
    std::fprintf(stderr, "FAIL: %s: no frame pair\n", setup.name);
    return 20;
  }
  const Darkening dark =
      darkening(pair, setup.taa ? kTaaJitterLevels : 0);
  const std::uint32_t cx = pair.hot.width / 3U;
  const std::uint32_t cy = pair.hot.height / 2U;
  const double controlBlack = block_level(pair.black, cx, cy, 4U);
  const double controlHot = block_level(pair.hot, cx, cy, 4U);
  std::printf("%s: %ux%u, darker pixels %u (deepest %d), control %.1f -> "
              "%.1f\n",
              setup.name, pair.hot.width, pair.hot.height, dark.pixels,
              dark.deepest, controlBlack, controlHot);
  if (!hot_cube_is_white(pair.hot)) {
    std::fprintf(stderr, "FAIL: %s: the hot cube does not read white\n",
                 setup.name);
    return 21;
  }
  if (!setup.autoExposure && (dark.pixels != 0U)) {
    std::fprintf(stderr, "FAIL: %s: adding light darkened %u pixels\n",
                 setup.name, dark.pixels);
    return 22;
  }
  if (setup.autoExposure && (controlHot < controlBlack * kExposureKeep)) {
    std::fprintf(stderr, "FAIL: %s: the hot cube blacked out the exposure\n",
                 setup.name);
    return 23;
  }
  return 0;
}

constexpr Setup kSetups[] = {
    {"scale100", 1.0F, false, false},  {"scale50", 0.5F, false, false},
    {"scale25", 0.25F, false, false},  {"scale100_taa", 1.0F, true, false},
    {"scale50_taa", 0.5F, true, false}, {"scale100_exposure", 1.0F, false, true},
};

/// Every setup at the window's current size.
int check_setups(engine::EnginePipeline &pipeline, World &world,
                 Entity hot) noexcept {
  for (const Setup &setup : kSetups) {
    const int result = check_setup(pipeline, world, hot, setup);
    if (result != 0) {
      return result;
    }
  }
  return 0;
}

int run(engine::EnginePipeline &pipeline, World &world) noexcept {
  checked(engine::core::cvar_set_string("r_fog_mode", "off"), "r_fog_mode");
  checked(engine::core::cvar_set_bool("r_height_fog", false), "r_height_fog");
  checked(engine::core::cvar_set_bool("r_bloom", true), "r_bloom");
  checked(engine::core::cvar_set_bool("r_ssao", false), "r_ssao");
  checked(engine::core::cvar_set_bool("r_fxaa", false), "r_fxaa");
  checked(engine::core::cvar_set_float("r_exposure", 1.0F), "r_exposure");
  checked(engine::core::cvar_set_int("r_tonemap_operator", 1),
          "r_tonemap_operator");

  const Entity hot =
      add_cube(world, engine::math::Vec3(1.2F, 0.0F, -4.0F), 0.4F, kBlackPath);
  if ((add_cube(world, engine::math::Vec3(-1.2F, 0.0F, -4.0F), 1.0F,
                kControlPath) == kInvalidEntity) ||
      (hot == kInvalidEntity) ||
      !engine::tests::look_from(world, engine::math::Vec3(0.0F, 0.0F, 0.0F),
                                engine::math::Vec3(0.0F, 0.0F, -1.0F))) {
    return 10;
  }
  CapturedFrame probe{};
  if (!engine::tests::settle_frames(pipeline, 6) ||
      !engine::tests::capture_presented_frame(pipeline, "post_nonfinite.tga",
                                              &probe)) {
    std::printf("SKIPPED: the device returned no back-buffer readback\n");
    return 0;
  }
  const int first = check_setups(pipeline, world, hot);
  if (first != 0) {
    return first;
  }
  engine::core::WindowGeometry geometry{};
  geometry.width = 800;
  geometry.height = 600;
  if (!engine::core::platform_apply_window_geometry(geometry)) {
    std::fprintf(stderr, "FAIL: the window refused 800x600\n");
    return 11;
  }
  return check_setups(pipeline, world, hot);
}

} // namespace

int main() {
  if (!engine::tests::enter_asset_root() || !write_project_files()) {
    std::fprintf(stderr, "FAIL: could not write the test materials\n");
    remove_project_files();
    return 1;
  }
  const int result =
      engine::tests::run_gpu_scene_test("post_nonfinite_gpu_test", &run);
  remove_project_files();
  return result;
}
