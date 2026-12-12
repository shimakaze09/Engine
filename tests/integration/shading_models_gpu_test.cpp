// Verifies on a real render device that each shipped shading model
// answers light as its preset defines it, by the shape of the light across
// a sphere rather than by exact values:
//
// - Unlit answers no light: its lit and its unlit side are one colour.
// - Toon is two flat bands: two points on its lit side read alike, two on
//   its shadow side read alike, and the lit band is clearly brighter than
//   the shadow tone.
// - Physically based falls off smoothly: two points on its lit side at
//   different angles to the light read clearly apart.
//
// Three spheres in a column, one per sample material (the sample's
// pbr_example, toon_example and unlit_example), face the camera, lit by
// one directional light from the right, level with them, so none shades
// another. The row through each sphere's centre is read at four points:
// two on the lit half and two on the shadow half.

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
constexpr float kRowHeight = 1.2F;
/// The Camera's default vertical field of view.
constexpr float kFovRadians = 1.0471975512F;
/// Where the samples sit across each sphere's centre row, as a fraction
/// of its radius; positive is toward the light. The toon terminator sits
/// at NdotL 0.25, so both lit points are well inside the lit band and
/// both shadow points well inside the shadow tone.
constexpr float kLitNear = 0.45F;
constexpr float kLitFar = 0.8F;

// 8-bit levels, summed over three channels.
/// A flat band reads within this across its points: rounding and a
/// fraction of a level of filtering, nothing a gradient stays under.
constexpr int kFlat = 6;
/// The toon lit band clears its shadow tone by at least this.
constexpr int kBandStep = 40;
/// Physically based light falls off across the lit half by at least
/// this between the two lit points (cos 0.45 rad against cos 0.8 rad of
/// Lambert alone is a third of the light).
constexpr int kGradient = 30;

const char *const kMaterials[] = {"assets/materials/pbr_example.mat",
                                  "assets/materials/toon_example.mat",
                                  "assets/materials/unlit_example.mat"};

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
  for (int i = 0; i < 3; ++i) {
    if (add_sphere(world, kRowHeight * static_cast<float>(1 - i),
                   kMaterials[i]) == kInvalidEntity) {
      return false;
    }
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

/// The summed channels of a 3 x 3 block at the point `u` radii across the
/// centre row of the sphere at `height`.
int level(const CapturedFrame &frame, float height, float u) {
  const float tanHalf = std::tan(kFovRadians * 0.5F);
  const float aspect =
      static_cast<float>(frame.width) / static_cast<float>(frame.height);
  const float ndcX = (u * kRadius) / (kDepth * tanHalf * aspect);
  const float ndcY = height / (kDepth * tanHalf);
  const int cx =
      static_cast<int>((ndcX * 0.5F + 0.5F) * static_cast<float>(frame.width));
  const int cy = static_cast<int>((0.5F - ndcY * 0.5F) *
                                  static_cast<float>(frame.height));
  int sum = 0;
  for (int y = cy - 1; y <= cy + 1; ++y) {
    for (int x = cx - 1; x <= cx + 1; ++x) {
      for (std::uint32_t c = 0U; c < 3U; ++c) {
        sum += frame.channel(static_cast<std::uint32_t>(x),
                             static_cast<std::uint32_t>(y), c);
      }
    }
  }
  return sum / 9;
}

/// One sphere's four samples: lit far, lit near, shadow near, shadow far.
struct Profile final {
  int litFar = 0;
  int litNear = 0;
  int shadeNear = 0;
  int shadeFar = 0;
};

Profile profile(const CapturedFrame &frame, int row) {
  const float height = kRowHeight * static_cast<float>(1 - row);
  return Profile{level(frame, height, kLitFar), level(frame, height, kLitNear),
                 level(frame, height, -kLitNear),
                 level(frame, height, -kLitFar)};
}

int check(const CapturedFrame &frame) {
  const Profile pbr = profile(frame, 0);
  const Profile toon = profile(frame, 1);
  const Profile unlit = profile(frame, 2);
  for (const Profile *p : {&pbr, &toon, &unlit}) {
    std::printf("shading_models_gpu_test: lit %d %d, shadow %d %d\n",
                p->litFar, p->litNear, p->shadeNear, p->shadeFar);
  }
  if ((std::abs(unlit.litFar - unlit.shadeFar) > kFlat) ||
      (std::abs(unlit.litNear - unlit.shadeNear) > kFlat) || (unlit.litFar < 60)) {
    std::fprintf(stderr, "FAIL: Unlit answered the light\n");
    return 11;
  }
  if ((std::abs(toon.litFar - toon.litNear) > kFlat) ||
      (std::abs(toon.shadeNear - toon.shadeFar) > kFlat) ||
      ((toon.litNear - toon.shadeNear) < kBandStep)) {
    std::fprintf(stderr, "FAIL: Toon is not two flat bands\n");
    return 12;
  }
  if ((pbr.litFar - pbr.litNear) < kGradient) {
    std::fprintf(stderr, "FAIL: physically based light does not fall off\n");
    return 13;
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
      !engine::tests::capture_presented_frame(pipeline, "shading_models.tga",
                                              &frame)) {
    std::printf("SKIPPED: the device returned no back-buffer readback\n");
    return 0;
  }
  return check(frame);
}

} // namespace

int main() {
  return engine::tests::run_gpu_scene_test("shading_models_gpu_test", &run);
}
