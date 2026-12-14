// Verifies on a real render device that a material naming an authored
// surface draws through the program the surface cooked into, not through
// its shading model's preset. The driver (authored_surface_gpu_test.cmake)
// cooks tests/data/soft_toon.surface -- the toon preset's two bands with
// the terminator moved from NdotL 0.25 to 0.6 and a blue shadow tone --
// into the sample project, beside a toon material that names it; this
// host draws that material and the preset's toon_example, which shares
// its albedo, and reads each across its centre row:
//
// - At NdotL 0.45, between the two terminators, the preset is in its lit
//   band and the authored surface in its shadow tone, which is flat with
//   the rest of its shadow side.
// - The authored surface's lit band is still there, at NdotL 0.8.
// - The authored shadow tone is blue, where the preset's shadow tone
//   keeps the albedo's warm balance.
//
// Two spheres in a column face the camera, lit by one directional light
// from the right, level with them, so neither shades the other.

#include "../gpu_scene_fixture.h"

#include <cmath>
#include <cstdio>
#include <cstdlib>

namespace {

using engine::runtime::Entity;
using engine::runtime::kInvalidEntity;
using engine::runtime::World;
using engine::tests::CapturedFrame;

constexpr float kDepth = 4.0F;
constexpr float kRadius = 0.5F;
constexpr float kRowHeight = 0.7F;
/// The Camera's default vertical field of view.
constexpr float kFovRadians = 1.0471975512F;
/// Points across a sphere's centre row, as a fraction of its radius,
/// which is NdotL for a light level with it from the right: the lit
/// band of both, the gap between the two terminators, and deep shadow.
constexpr float kLit = 0.8F;
constexpr float kBetween = 0.45F;
constexpr float kShadow = -0.8F;

// 8-bit levels.
/// A flat band reads within this, summed over three channels: rounding
/// and a fraction of a level of filtering, nothing a band edge stays
/// under.
constexpr int kFlat = 6;
/// A lit band clears its shadow tone by at least this, summed.
constexpr int kBandStep = 40;
/// How far one channel leads another for a tone to count as tinted.
constexpr int kTint = 4;

const char *const kPreset = "assets/materials/toon_example.mat";
const char *const kAuthored = "assets/materials/authored_surface_test.mat";

Entity add_sphere(World &world, float height, const char *material) {
  engine::runtime::Transform transform{};
  transform.position = engine::math::Vec3(0.0F, height, -kDepth);
  const Entity sphere = world.create_scene_object(transform);
  engine::runtime::MeshComponent mesh{};
  mesh.meshAssetId =
      engine::content::make_asset_id_from_path("builtin://sphere");
  mesh.materialAssetId = engine::content::make_asset_id_from_path(material);
  return ((sphere != kInvalidEntity) && world.add_mesh_component(sphere, mesh))
             ? sphere
             : kInvalidEntity;
}

bool author_scene(World &world) {
  if ((add_sphere(world, kRowHeight, kPreset) == kInvalidEntity) ||
      (add_sphere(world, -kRowHeight, kAuthored) == kInvalidEntity)) {
    return false;
  }
  const Entity sun = world.create_scene_object();
  engine::runtime::LightComponent light{};
  // Travelling along -X: the light comes from the right, level with the
  // spheres, so each lit half faces it and nothing casts onto another.
  light.direction = engine::math::Vec3(-1.0F, 0.0F, 0.0F);
  light.intensity = 2.0F;
  return (sun != kInvalidEntity) && world.add_light_component(sun, light) &&
         engine::tests::look_from(world, engine::math::Vec3(0.0F, 0.0F, 0.0F),
                                  engine::math::Vec3(0.0F, 0.0F, -1.0F));
}

/// One point's channels, averaged over a 3 x 3 block.
struct Colour final {
  int red = 0;
  int green = 0;
  int blue = 0;
  int sum() const noexcept { return red + green + blue; }
};

/// The colour at the point `u` radii across the centre row of the sphere
/// at `height`.
Colour sample(const CapturedFrame &frame, float height, float u) {
  const float tanHalf = std::tan(kFovRadians * 0.5F);
  const float aspect =
      static_cast<float>(frame.width) / static_cast<float>(frame.height);
  const float ndcX = (u * kRadius) / (kDepth * tanHalf * aspect);
  const float ndcY = height / (kDepth * tanHalf);
  const int cx =
      static_cast<int>((ndcX * 0.5F + 0.5F) * static_cast<float>(frame.width));
  const int cy =
      static_cast<int>((0.5F - ndcY * 0.5F) * static_cast<float>(frame.height));
  int channels[3] = {};
  for (int y = cy - 1; y <= cy + 1; ++y) {
    for (int x = cx - 1; x <= cx + 1; ++x) {
      for (std::uint32_t c = 0U; c < 3U; ++c) {
        channels[c] += frame.channel(static_cast<std::uint32_t>(x),
                                     static_cast<std::uint32_t>(y), c);
      }
    }
  }
  // The frame's channels run blue, green, red.
  return Colour{channels[2] / 9, channels[1] / 9, channels[0] / 9};
}

/// One sphere's three samples.
struct Profile final {
  Colour lit;
  Colour between;
  Colour shadow;
};

Profile profile(const CapturedFrame &frame, float height) {
  return Profile{sample(frame, height, kLit), sample(frame, height, kBetween),
                 sample(frame, height, kShadow)};
}

void print(const char *name, const Profile &p) {
  for (const Colour *c : {&p.lit, &p.between, &p.shadow}) {
    std::printf("authored_surface_gpu_test: %s %d/%d/%d\n", name, c->red,
                c->green, c->blue);
  }
}

int check(const CapturedFrame &frame) {
  const Profile preset = profile(frame, kRowHeight);
  const Profile authored = profile(frame, -kRowHeight);
  print("preset", preset);
  print("authored", authored);
  if ((preset.between.sum() - preset.shadow.sum()) < kBandStep) {
    std::fprintf(stderr, "FAIL: the preset is not lit at NdotL 0.45\n");
    return 11;
  }
  if (std::abs(authored.between.sum() - authored.shadow.sum()) > kFlat) {
    std::fprintf(stderr, "FAIL: the authored surface is not in its shadow "
                         "tone at NdotL 0.45; it drew with another "
                         "terminator\n");
    return 12;
  }
  if ((authored.lit.sum() - authored.between.sum()) < kBandStep) {
    std::fprintf(stderr, "FAIL: the authored surface has no lit band\n");
    return 13;
  }
  if ((authored.shadow.blue - authored.shadow.red) < kTint) {
    std::fprintf(stderr, "FAIL: the authored shadow tone is not blue\n");
    return 14;
  }
  if ((preset.shadow.red - preset.shadow.blue) < kTint) {
    std::fprintf(stderr, "FAIL: the preset's shadow tone is not warm, so "
                         "the blue one proves nothing\n");
    return 15;
  }
  return 0;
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
  if (!author_scene(world)) {
    return 10;
  }
  CapturedFrame frame{};
  if (!engine::tests::settle_frames(pipeline, 30) ||
      !engine::tests::capture_presented_frame(pipeline, "authored_surface.tga",
                                              &frame)) {
    std::printf("SKIPPED: the device returned no back-buffer readback\n");
    return 0;
  }
  return check(frame);
}

} // namespace

int main() {
  return engine::tests::run_gpu_scene_test("authored_surface_gpu_test", &run);
}
