// Verifies on a real render device that bloom's glow is the same share of
// the view at every drawable size (#1593). One small emissive cube sits in
// the middle of the view; the glow is the frame with bloom less the frame
// without it, averaged over rings around the cube whose radii are
// fractions of the view's height. At window sizes 1280 x 720 and
// 800 x 600, each at render scales 1, 0.5 and 0.25 (drawables 720 down to
// 150 tall), every ring must match the 1280 x 720, scale-1 frame's ring.
// Before the fix the chain was six levels from half the drawable, so the
// glow spanned a fixed count of drawable pixels: four times wider, and
// dimmer, at scale 0.25 than at 1. Drawables past the window's size (4K,
// 8K) are covered by engine_unit_bloom_chain_layout, not drawn here.

#include "../gpu_scene_fixture.h"

#include "engine/content/asset_identity.h"
#include "engine/core/platform.h"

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
using engine::tests::checked;

constexpr const char *kGlowPath = "assets/materials/bloom_extent_glow.mat";
constexpr const char *kGlowGuid = "5d8c2a71-3e94-4b0f-a6d2-7f1b9c4e0a38";

/// The rings' edges, as fractions of the view's height from the cube's
/// centre. The cube's own edge is at about 0.03, so the first ring starts
/// clear of it, and the last ends inside the 4:3 view's half-width.
constexpr int kRings = 6;
constexpr double kRingEdges[kRings + 1] = {0.06, 0.08, 0.11, 0.15,
                                           0.20, 0.27, 0.36};

/// How far a ring's glow may differ from the reference frame's, in 8-bit
/// levels plus a share of the reference ring's own level.
constexpr double kAbsoluteLevels = 1.0;
constexpr double kRelativeShare = 0.15;

bool write_text(const std::string &path, const std::string &text) {
  std::ofstream file(path, std::ios::binary | std::ios::trunc);
  file << text;
  file.close();
  return !file.fail();
}

bool write_project_files() {
  std::error_code ec{};
  std::filesystem::create_directories("assets/materials", ec);
  return !ec &&
         write_text(std::string(kGlowPath) + ".meta",
                    std::string("{\"schemaVersion\": 1, \"guid\": \"") +
                        kGlowGuid + "\"}\n") &&
         write_text(kGlowPath, "{\"version\":4,\"shadingModel\":\"pbr\","
                               "\"albedo\":[0,0,0],\"metallic\":0,"
                               "\"roughness\":1,\"emissive\":[40,40,40]}");
}

void remove_project_files() {
  std::error_code ec{};
  std::filesystem::remove(kGlowPath, ec);
  std::filesystem::remove(std::string(kGlowPath) + ".meta", ec);
}

bool add_glow_cube(World &world) {
  engine::runtime::Transform transform{};
  transform.position = engine::math::Vec3(0.0F, 0.0F, -4.0F);
  transform.scale = engine::math::Vec3(0.3F, 0.3F, 0.3F);
  const Entity cube = world.create_scene_object(transform);
  engine::runtime::MeshComponent mesh{};
  mesh.meshAssetId = engine::content::make_asset_id_from_path("builtin://cube");
  mesh.materialAssetId = engine::content::make_asset_id_from_path(kGlowPath);
  return (cube != kInvalidEntity) && world.add_mesh_component(cube, mesh);
}

/// The glow in each ring: the mean, over the ring's pixels and channels,
/// of the bloom frame less the plain one, in 8-bit levels.
struct Profile final {
  double ring[kRings] = {};
};

Profile glow_profile(const CapturedFrame &plain, const CapturedFrame &bloom) {
  Profile profile{};
  int counts[kRings] = {};
  const double cx = 0.5 * static_cast<double>(plain.width);
  const double cy = 0.5 * static_cast<double>(plain.height);
  const double height = static_cast<double>(plain.height);
  for (std::uint32_t y = 0U; y < plain.height; ++y) {
    for (std::uint32_t x = 0U; x < plain.width; ++x) {
      const double r = std::hypot(static_cast<double>(x) + 0.5 - cx,
                                  static_cast<double>(y) + 0.5 - cy) /
                       height;
      for (int k = 0; k < kRings; ++k) {
        if ((r < kRingEdges[k]) || (r >= kRingEdges[k + 1])) {
          continue;
        }
        for (std::uint32_t c = 0U; c < 3U; ++c) {
          profile.ring[k] +=
              static_cast<double>(bloom.channel(x, y, c) - plain.channel(x, y, c));
        }
        counts[k] += 3;
      }
    }
  }
  for (int k = 0; k < kRings; ++k) {
    profile.ring[k] /= (counts[k] > 0) ? static_cast<double>(counts[k]) : 1.0;
  }
  return profile;
}

/// The glow profile at `renderScale`, from a plain and a bloom frame.
bool capture_profile(engine::EnginePipeline &pipeline, const char *name,
                     float renderScale, Profile *out) noexcept {
  checked(engine::core::cvar_set_float("r_render_scale", renderScale),
          "r_render_scale");
  CapturedFrame plain{};
  CapturedFrame bloom{};
  const std::string base = std::string("bloom_extent_") + name;
  checked(engine::core::cvar_set_bool("r_bloom", false), "r_bloom");
  if (!engine::tests::settle_frames(pipeline, 8) ||
      !engine::tests::capture_presented_frame(
          pipeline, (base + "_plain.tga").c_str(), &plain)) {
    return false;
  }
  checked(engine::core::cvar_set_bool("r_bloom", true), "r_bloom");
  if (!engine::tests::settle_frames(pipeline, 8) ||
      !engine::tests::capture_presented_frame(
          pipeline, (base + "_bloom.tga").c_str(), &bloom) ||
      (plain.width != bloom.width) || (plain.height != bloom.height)) {
    return false;
  }
  *out = glow_profile(plain, bloom);
  std::printf("%s %ux%u:", name, plain.width, plain.height);
  for (int k = 0; k < kRings; ++k) {
    std::printf(" %.2f", out->ring[k]);
  }
  std::printf("\n");
  return true;
}

/// One drawable the glow is held at: a window size and a render scale.
struct Setup final {
  const char *name = "";
  int windowWidth = 0;
  int windowHeight = 0;
  float renderScale = 1.0F;
};

constexpr Setup kSetups[] = {
    {"720_scale100", 1280, 720, 1.0F}, {"720_scale50", 1280, 720, 0.5F},
    {"720_scale25", 1280, 720, 0.25F}, {"600_scale100", 800, 600, 1.0F},
    {"600_scale50", 800, 600, 0.5F},   {"600_scale25", 800, 600, 0.25F},
};

/// How many of `profile`'s rings stray from `reference` by more than the
/// tolerance, each one printed.
int strays(const Setup &setup, const Profile &profile,
           const Profile &reference) noexcept {
  int count = 0;
  for (int k = 0; k < kRings; ++k) {
    const double allowed =
        kAbsoluteLevels + kRelativeShare * reference.ring[k];
    const double delta = std::fabs(profile.ring[k] - reference.ring[k]);
    if (delta > allowed) {
      std::fprintf(stderr,
                   "FAIL: %s: ring %.2f-%.2f glows %.2f, the reference %.2f "
                   "(allowed %.2f)\n",
                   setup.name, kRingEdges[k], kRingEdges[k + 1],
                   profile.ring[k], reference.ring[k], allowed);
      ++count;
    }
  }
  return count;
}

bool apply_window(const Setup &setup) noexcept {
  engine::core::WindowGeometry geometry{};
  geometry.width = setup.windowWidth;
  geometry.height = setup.windowHeight;
  return engine::core::platform_apply_window_geometry(geometry);
}

int check_setups(engine::EnginePipeline &pipeline) noexcept {
  Profile reference{};
  int failures = 0;
  for (const Setup &setup : kSetups) {
    Profile profile{};
    if (!apply_window(setup) ||
        !capture_profile(pipeline, setup.name, setup.renderScale, &profile)) {
      std::fprintf(stderr, "FAIL: %s: no frame pair\n", setup.name);
      return 20;
    }
    if (&setup == &kSetups[0]) {
      reference = profile;
      if (reference.ring[0] < 4.0) {
        std::fprintf(stderr, "FAIL: the reference frame shows no glow\n");
        return 21;
      }
    }
    failures += strays(setup, profile, reference);
  }
  return (failures == 0) ? 0 : 22;
}

int run(engine::EnginePipeline &pipeline, World &world) noexcept {
  CapturedFrame first{};
  if (!engine::tests::settle_frames(pipeline, 6) ||
      !engine::tests::capture_presented_frame(pipeline, "bloom_extent.tga",
                                              &first)) {
    std::printf("SKIPPED: the device returned no back-buffer readback\n");
    return 0;
  }
  engine::runtime::reset_world(world);
  checked(engine::core::cvar_set_string("r_fog_mode", "off"), "r_fog_mode");
  checked(engine::core::cvar_set_bool("r_height_fog", false), "r_height_fog");
  checked(engine::core::cvar_set_bool("r_ssao", false), "r_ssao");
  checked(engine::core::cvar_set_bool("r_fxaa", false), "r_fxaa");
  checked(engine::core::cvar_set_bool("r_taa", false), "r_taa");
  checked(engine::core::cvar_set_bool("r_auto_exposure", false),
          "r_auto_exposure");
  checked(engine::core::cvar_set_float("r_exposure", 1.0F), "r_exposure");
  if (!add_glow_cube(world) ||
      !engine::tests::look_from(world, engine::math::Vec3(0.0F, 0.0F, 0.0F),
                                engine::math::Vec3(0.0F, 0.0F, -1.0F))) {
    return 10;
  }
  return check_setups(pipeline);
}

} // namespace

int main() {
  if (!engine::tests::enter_asset_root() || !write_project_files()) {
    std::fprintf(stderr, "FAIL: could not write the test material\n");
    remove_project_files();
    return 1;
  }
  const int result =
      engine::tests::run_gpu_scene_test("bloom_extent_gpu_test", &run);
  remove_project_files();
  return result;
}
