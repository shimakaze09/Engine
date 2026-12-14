// Verifies on a real render device that a mesh on one of its camera's
// overlay layers shows its material's authored colour exactly, drawn over
// the finished image after the display transform (#637). The sample's
// unlit_example material (albedo 1, 0.35, 0.45) went through exposure and
// the tonemap like any scene radiance and showed as (231, 185, 199) where
// its author expected the plain pink the material says.
//
// A grey unlit backdrop fills the view. In front of its left half hangs a
// cube on the overlay layer; behind the backdrop, at the same place on the
// right, hangs another, which the backdrop hides in depth. Both show the
// material's albedo display-encoded, to one 8-bit code value, at exposure
// 1 with FXAA off and at exposure 4 with FXAA on, while the backdrop
// between them brightens with the exposure: the transform reached the
// scene and not the overlay, and the overlay is drawn over the scene
// rather than sorted into it, whichever target holds the finished image.

#include "../gpu_scene_fixture.h"

#include "engine/content/asset_identity.h"

#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <filesystem>
#include <fstream>
#include <string>
#include <system_error>

namespace {

using engine::runtime::Entity;
using engine::runtime::kInvalidEntity;
using engine::runtime::World;
using engine::tests::CapturedFrame;

constexpr const char *kOverlayMaterial = "assets/materials/unlit_example.mat";
constexpr const char *kBackdropPath = "assets/materials/overlay_backdrop.mat";
constexpr const char *kBackdropGuid = "c4d6f791-b21d-45e9-8a0e-e6879c13b53a";

/// The render layer the overlay cubes are on and the camera overlays.
constexpr std::uint32_t kOverlayLayer = 0x8U;

/// The overlay material's albedo, linear, red green blue.
constexpr float kAlbedo[3] = {1.0F, 0.35F, 0.45F};

/// One 8-bit code value: the unorm conversion rounds to nearest within
/// 0.6 of a step, and a half-float target (FXAA's) keeps a step's
/// fraction near this range, so the stored value is the nearest code or
/// the one beside it.
constexpr int kCodeTolerance = 1;

bool write_backdrop() {
  std::error_code ec{};
  std::filesystem::create_directories("assets/materials", ec);
  std::ofstream meta(std::string(kBackdropPath) + ".meta", std::ios::trunc);
  meta << "{\"schemaVersion\": 1, \"guid\": \"" << kBackdropGuid << "\"}\n";
  meta.close();
  std::ofstream material(kBackdropPath, std::ios::trunc);
  material << "{\"version\":4,\"shadingModel\":\"unlit\","
              "\"albedo\":[0.05,0.05,0.05]}";
  material.close();
  return !ec && !meta.fail() && !material.fail();
}

void remove_backdrop() {
  std::error_code ec{};
  std::filesystem::remove(kBackdropPath, ec);
  std::filesystem::remove(std::string(kBackdropPath) + ".meta", ec);
}

/// The 8-bit sRGB code of linear `value` (IEC 61966-2-1).
int srgb_code(float value) noexcept {
  const double c = static_cast<double>(value);
  const double encoded = (c <= 0.0031308)
                             ? (c * 12.92)
                             : ((1.055 * std::pow(c, 1.0 / 2.4)) - 0.055);
  return static_cast<int>(std::lround(encoded * 255.0));
}

Entity add_cube(World &world, const engine::math::Vec3 &position, float scale,
                const char *materialPath, std::uint32_t layers) {
  engine::runtime::Transform transform{};
  transform.position = position;
  transform.scale = engine::math::Vec3(scale, scale, scale);
  const Entity cube = world.create_scene_object(transform);
  engine::runtime::MeshComponent mesh{};
  mesh.meshAssetId = engine::content::make_asset_id_from_path("builtin://cube");
  mesh.materialAssetId = engine::content::make_asset_id_from_path(materialPath);
  mesh.layers = layers;
  return ((cube != kInvalidEntity) && world.add_mesh_component(cube, mesh))
             ? cube
             : kInvalidEntity;
}

/// Gives the scene's one camera the overlay layer.
bool overlay_the_layer(World &world) noexcept {
  Entity camera = kInvalidEntity;
  world.for_each<engine::runtime::CameraComponent>(
      [&](Entity entity, const engine::runtime::CameraComponent &) {
        camera = entity;
      });
  engine::runtime::CameraComponent *component =
      world.get_camera_component_ptr(camera);
  if (component == nullptr) {
    return false;
  }
  component->overlayMask = kOverlayLayer;
  return true;
}

/// How many pixels of the 7x7 block at (`cx`, `cy`) are more than one code
/// value from the albedo's display encoding in any channel.
int off_colour(const CapturedFrame &frame, int cx, int cy) noexcept {
  int off = 0;
  for (int y = cy - 3; y <= cy + 3; ++y) {
    for (int x = cx - 3; x <= cx + 3; ++x) {
      for (std::uint32_t c = 0U; c < 3U; ++c) {
        // channel 0 is blue, 2 red: the albedo's index is 2 - c.
        const int want = srgb_code(kAlbedo[2U - c]);
        const int got = static_cast<int>(frame.channel(
            static_cast<std::uint32_t>(x), static_cast<std::uint32_t>(y), c));
        off += (std::abs(got - want) > kCodeTolerance) ? 1 : 0;
      }
    }
  }
  return off;
}

double grey_at(const CapturedFrame &frame, int cx, int cy) noexcept {
  double sum = 0.0;
  for (std::uint32_t c = 0U; c < 3U; ++c) {
    sum += frame.channel(static_cast<std::uint32_t>(cx),
                         static_cast<std::uint32_t>(cy), c);
  }
  return sum / 3.0;
}

/// Renders at `exposure` with FXAA `fxaa`, checks both overlay cubes and
/// returns the backdrop's level through `backdrop`; 0, or a failure code.
int render_and_check(engine::EnginePipeline &pipeline, float exposure,
                     bool fxaa, double *backdrop) noexcept {
  using engine::tests::checked;
  checked(engine::core::cvar_set_float("r_exposure", exposure), "r_exposure");
  checked(engine::core::cvar_set_bool("r_fxaa", fxaa), "r_fxaa");
  CapturedFrame frame{};
  if (!engine::tests::settle_frames(pipeline, 30) ||
      !engine::tests::capture_presented_frame(pipeline, "overlay_layer.tga",
                                              &frame)) {
    return -1;
  }
  const int cy = static_cast<int>(frame.height / 2U);
  // The cubes cover about a sixth of the width around a third in from
  // either side.
  const int front = off_colour(frame, static_cast<int>(frame.width / 3U), cy);
  const int behind =
      off_colour(frame, static_cast<int>((frame.width * 2U) / 3U), cy);
  *backdrop = grey_at(frame, static_cast<int>(frame.width / 2U), cy);
  std::printf("exposure %.0f, fxaa %d: %d and %d channels off the albedo, "
              "backdrop %.1f\n",
              static_cast<double>(exposure), fxaa ? 1 : 0, front, behind,
              *backdrop);
  if (front != 0) {
    std::fprintf(stderr, "FAIL: the overlay cube in front is not the "
                         "material's colour\n");
    return 11;
  }
  return (behind != 0) ? 12 : 0;
}

int run(engine::EnginePipeline &pipeline, World &world) noexcept {
  using engine::tests::checked;
  checked(engine::core::cvar_set_string("r_fog_mode", "off"), "r_fog_mode");
  checked(engine::core::cvar_set_bool("r_height_fog", false), "r_height_fog");
  checked(engine::core::cvar_set_bool("r_bloom", false), "r_bloom");
  checked(engine::core::cvar_set_bool("r_ssao", false), "r_ssao");
  checked(engine::core::cvar_set_bool("r_auto_exposure", false),
          "r_auto_exposure");
  constexpr std::uint32_t kScene = engine::math::kRenderLayerDefault;
  // The cube behind sits where the front one does, mirrored, at six times
  // the distance and size: the same size on screen, deep behind the
  // backdrop's front face at z = -6.
  if ((add_cube(world, engine::math::Vec3(0.0F, 0.0F, -12.0F), 12.0F,
                kBackdropPath, kScene) == kInvalidEntity) ||
      (add_cube(world, engine::math::Vec3(-1.2F, 0.0F, -4.0F), 1.0F,
                kOverlayMaterial, kOverlayLayer) == kInvalidEntity) ||
      (add_cube(world, engine::math::Vec3(7.2F, 0.0F, -24.0F), 6.0F,
                kOverlayMaterial, kOverlayLayer) == kInvalidEntity) ||
      !engine::tests::look_from(world, engine::math::Vec3(0.0F, 0.0F, 0.0F),
                                engine::math::Vec3(0.0F, 0.0F, -1.0F)) ||
      !overlay_the_layer(world)) {
    return 10;
  }
  double dim = 0.0;
  double bright = 0.0;
  int result = render_and_check(pipeline, 1.0F, false, &dim);
  if (result == 0) {
    result = render_and_check(pipeline, 4.0F, true, &bright);
  }
  if (result < 0) {
    std::printf("SKIPPED: the device returned no back-buffer readback\n");
    return 0;
  }
  if (result != 0) {
    return result;
  }
  // Four times the light through the tonemap lifts the grey by far more
  // than the tolerance; an unchanged backdrop means the exposure never
  // reached the image, and the overlay's constancy proves nothing.
  if (bright < dim + 20.0) {
    std::fprintf(stderr,
                 "FAIL: the exposure did not reach the scene (%.1f "
                 "then %.1f)\n",
                 dim, bright);
    return 13;
  }
  return 0;
}

} // namespace

int main() {
  if (!engine::tests::enter_asset_root() || !write_backdrop()) {
    std::fprintf(stderr, "FAIL: could not write the backdrop material\n");
    remove_backdrop();
    return 1;
  }
  const int result =
      engine::tests::run_gpu_scene_test("overlay_layer_gpu_test", &run);
  remove_backdrop();
  return result;
}
