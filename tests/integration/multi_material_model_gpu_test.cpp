// Host for engine_integration_multi_material_model_gpu: places the model
// prefab the real packer cooked from tests/data/three_materials.gltf, a
// glTF mesh of three quads side by side, each primitive its own material
// (red and blue unlit, green lit), with importSettings.primitivesAsSections
// and importAllPrimitives, and checks on a real render device that the one
// entity draws each section with its own material: red on the left, green
// in the middle (drawn into the G-buffer, the others forward), blue on the
// right. The driver script cooks the model into the sample project's
// assets before this runs, so the mount walk catalogues the cooked mesh,
// materials and prefab by their stamp, and removes them after.

#include "../gpu_scene_fixture.h"

#include "engine/runtime/prefab_serializer.h"

#include <array>
#include <cmath>
#include <cstdio>

namespace {

using engine::runtime::Entity;
using engine::runtime::kInvalidEntity;
using engine::runtime::World;
using engine::tests::CapturedFrame;

constexpr const char *kPrefabPath =
    "assets/multi_material_test/three_materials.prefab";

/// Where the quads' centres stand, in metres, and the camera's distance.
constexpr float kColumns[3] = {-2.0F, 0.0F, 2.0F};
constexpr float kDistance = 6.0F;

/// The mean red, green and blue over the (2r+1)^2 block centred on where
/// column `column`'s centre projects, through the 60-degree vertical
/// field of view look_from gives.
std::array<double, 3> column_colour(const CapturedFrame &frame, int column,
                                    int r) noexcept {
  const double aspect =
      static_cast<double>(frame.width) / static_cast<double>(frame.height);
  const double halfWidth =
      static_cast<double>(kDistance) * std::tan(0.5235987756) * aspect;
  const int cx = static_cast<int>(
      (0.5 + (static_cast<double>(kColumns[column]) / (2.0 * halfWidth))) *
      static_cast<double>(frame.width));
  const int cy = static_cast<int>(frame.height / 2U);
  std::array<double, 3> sum{};
  for (int y = cy - r; y <= cy + r; ++y) {
    for (int x = cx - r; x <= cx + r; ++x) {
      for (std::uint32_t c = 0U; c < 3U; ++c) {
        sum[c] += frame.channel(static_cast<std::uint32_t>(x),
                                static_cast<std::uint32_t>(y), c);
      }
    }
  }
  // The frame's channels run blue, green, red.
  const double count = static_cast<double>((2 * r + 1) * (2 * r + 1));
  return {sum[2] / count, sum[1] / count, sum[0] / count};
}

/// Whether channel `which` of `rgb` is at least `minimum` and each other
/// channel under a fifth of it.
bool dominated_by(const std::array<double, 3> &rgb, std::size_t which,
                  double minimum) noexcept {
  for (std::size_t c = 0U; c < 3U; ++c) {
    if ((c != which) && (rgb[c] >= 0.2 * rgb[which])) {
      return false;
    }
  }
  return rgb[which] >= minimum;
}

int run(engine::EnginePipeline &pipeline, World &world) noexcept {
  using engine::tests::capture_presented_frame;
  using engine::tests::checked;
  using engine::tests::settle_frames;

  checked(engine::core::cvar_set_string("r_fog_mode", "off"), "r_fog_mode");
  checked(engine::core::cvar_set_bool("r_height_fog", false), "r_height_fog");
  checked(engine::core::cvar_set_bool("r_bloom", false), "r_bloom");
  checked(engine::core::cvar_set_bool("r_ssao", false), "r_ssao");
  checked(engine::core::cvar_set_bool("r_fxaa", false), "r_fxaa");
  checked(engine::core::cvar_set_bool("r_auto_exposure", false),
          "r_auto_exposure");

  const Entity model = engine::runtime::instantiate_prefab(world, kPrefabPath);
  const Entity sun = world.create_scene_object();
  engine::runtime::LightComponent sunLight{};
  sunLight.direction = engine::math::Vec3(0.1F, -0.2F, -1.0F);
  sunLight.intensity = 3.0F;
  if ((model == kInvalidEntity) || (sun == kInvalidEntity) ||
      !world.add_light_component(sun, sunLight) ||
      !engine::tests::look_from(world,
                                engine::math::Vec3(0.0F, 0.0F, kDistance),
                                engine::math::Vec3(0.0F, 0.0F, 0.0F))) {
    std::fprintf(stderr, "FAIL: the cooked model prefab did not place\n");
    return 10;
  }

  CapturedFrame frame{};
  if (!settle_frames(pipeline, 30) ||
      !capture_presented_frame(pipeline, "multi_material_model.tga", &frame)) {
    std::printf("SKIPPED: the device returned no back-buffer readback\n");
    return 0;
  }
  const char *const names[3] = {"red section", "green section", "blue section"};
  const double minimums[3] = {128.0, 24.0, 128.0};
  int result = 0;
  for (int column = 0; column < 3; ++column) {
    const std::array<double, 3> rgb = column_colour(frame, column, 4);
    std::printf("%s: %.1f %.1f %.1f\n", names[column], rgb[0], rgb[1], rgb[2]);
    if (!dominated_by(rgb, static_cast<std::size_t>(column),
                      minimums[column])) {
      std::fprintf(stderr, "FAIL: the %s does not draw its own material\n",
                   names[column]);
      result = 11 + column;
    }
  }
  return result;
}

} // namespace

int main() {
  const int result =
      engine::tests::run_gpu_scene_test("multi_material_model_gpu_test", &run);
  return result;
}
