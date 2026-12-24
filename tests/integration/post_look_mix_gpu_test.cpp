// Verifies on a real render device that two looks blend as their finished
// images would mix (#1505): where a Post Volume's weight is half, a view
// whose camera and volume name different display transforms, or different
// grading LUTs, shows the mean of the two images, not either one.
//
// One unlit surface of linear 0.18 fills the frame, with bloom, auto
// exposure, FXAA and fog off and exposure 1, so the centre's level is what
// the finishing makes of it. The levels of the neutral and the ACES
// transforms with no profile are measured first. Two volumes, each a 1 m
// box with a 2 m blend, stand 20 m either side of the origin; the camera
// stands 2 m past one of them, at half its weight:
//
//   * camera profile neutral with no grade, volume profile ACES with none:
//     the mean of the neutral and ACES levels;
//   * camera profile neutral graded fully by an inverting LUT, volume
//     profile neutral graded fully by a LUT of constant level 64: the mean
//     of 255 less the neutral level and 64.
//
// A switch at half the weight, as the blend once did, shows one image and
// misses each mean by tens of levels. The profiles, LUTs, material and
// their sidecars are written into the asset directory before bootstrap.

#include "../cvar_int.h"
#include "../gpu_scene_fixture.h"

#include "engine/content/asset_identity.h"

#include <cmath>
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

/// One file the test writes, with its sidecar's identity.
struct Asset final {
  const char *path;
  const char *guid;
};

constexpr Asset kMaterial{"assets/materials/look_mix_grey.mat",
                          "1c4e7a92-3b65-4d08-8f21-a7c3e5d9b101"};
constexpr Asset kInvertLut{"assets/textures/look_mix_invert.tga",
                           "2d5f8ba3-4c76-4e19-9a32-b8d4f6eac202"};
constexpr Asset kConstantLut{"assets/textures/look_mix_constant.tga",
                             "3e6a9cb4-5d87-4f2a-ab43-c9e5a7fbd303"};
constexpr Asset kPlain{"assets/look_mix_plain.postprofile",
                       "4f7badc5-6e98-403b-bc54-dafb8a0ce404"};
constexpr Asset kAces{"assets/look_mix_aces.postprofile",
                      "5a8cbed6-7fa9-414c-8d65-ebac9b1df505"};
constexpr Asset kInverted{"assets/look_mix_inverted.postprofile",
                          "6b9dcfe7-80ba-425d-9e76-fcbdac2e0606"};
constexpr Asset kConstant{"assets/look_mix_constant.postprofile",
                          "7cae0af8-91cb-436e-af87-0dcebd3f1707"};
constexpr Asset kAssets[] = {kMaterial, kInvertLut, kConstantLut, kPlain,
                             kAces,     kInverted,  kConstant};

/// Cells of the LUT strips: 16, so 256 x 16 texels.
constexpr int kLutCells = 16;
/// The constant LUT's level.
constexpr int kConstantLevel = 64;
/// Where the volumes stand along x, in metres.
constexpr float kVolumeX = 20.0F;
/// Tolerance in 8-bit levels: each image within a level of its own
/// (post_profile_gpu's tolerance), so their mean within one.
constexpr double kLevelTolerance = 1.0;

bool write_text(const std::string &path, const std::string &text) {
  std::ofstream file(path, std::ios::binary | std::ios::trunc);
  file << text;
  file.close();
  return !file.fail();
}

std::string guid_ref(const Asset &asset) {
  return std::string("\"") + asset.guid + "\"";
}

std::string profile(const char *tonemap, const Asset *lut) {
  std::string text = std::string("{\"version\": 1, \"tonemap\": \"") + tonemap +
                     "\", \"exposure\": 1";
  if (lut != nullptr) {
    text += ", \"gradingLut\": " + guid_ref(*lut) + ", \"gradingStrength\": 1";
  }
  return text + "}\n";
}

/// A LUT strip as an uncompressed, top-left-origin TGA: inverting each
/// channel, or every texel at kConstantLevel.
bool write_lut(const char *path, bool invert) {
  const int width = kLutCells * kLutCells;
  std::vector<std::uint8_t> bytes = {0,
                                     0,
                                     2,
                                     0,
                                     0,
                                     0,
                                     0,
                                     0,
                                     0,
                                     0,
                                     0,
                                     0,
                                     static_cast<std::uint8_t>(width & 0xFF),
                                     static_cast<std::uint8_t>(width >> 8),
                                     static_cast<std::uint8_t>(kLutCells),
                                     0,
                                     24,
                                     0x20};
  const int step = 255 / (kLutCells - 1);
  for (int y = 0; y < kLutCells; ++y) {
    for (int x = 0; x < width; ++x) {
      // TGA stores blue, green, red.
      const int channels[3] = {x / kLutCells, y, x % kLutCells};
      for (const int c : channels) {
        bytes.push_back(static_cast<std::uint8_t>(invert ? (255 - step * c)
                                                         : kConstantLevel));
      }
    }
  }
  std::ofstream file(path, std::ios::binary | std::ios::trunc);
  file.write(reinterpret_cast<const char *>(bytes.data()),
             static_cast<std::streamsize>(bytes.size()));
  file.close();
  return !file.fail();
}

bool write_project_files() {
  std::error_code ec{};
  std::filesystem::create_directories("assets/materials", ec);
  std::filesystem::create_directories("assets/textures", ec);
  bool ok = !ec;
  for (const Asset &asset : kAssets) {
    ok = ok && write_text(std::string(asset.path) + ".meta",
                          std::string("{\"schemaVersion\": 1, \"guid\": ") +
                              guid_ref(asset) + "}\n");
  }
  return ok &&
         write_text(kMaterial.path, "{\"version\":4,\"shadingModel\":"
                                    "\"unlit\",\"albedo\":[0.18,0.18,0.18]}") &&
         write_lut(kInvertLut.path, true) &&
         write_lut(kConstantLut.path, false) &&
         write_text(kPlain.path, profile("neutral", nullptr)) &&
         write_text(kAces.path, profile("aces", nullptr)) &&
         write_text(kInverted.path, profile("neutral", &kInvertLut)) &&
         write_text(kConstant.path, profile("neutral", &kConstantLut));
}

void remove_project_files() {
  std::error_code ec{};
  for (const Asset &asset : kAssets) {
    std::filesystem::remove(asset.path, ec);
    std::filesystem::remove(std::string(asset.path) + ".meta", ec);
  }
}

engine::core::AssetRef ref_of(const Asset &asset) {
  engine::core::AssetRef ref{};
  static_cast<void>(engine::content::parse_asset_guid(asset.guid, &ref.guid));
  return ref;
}

double centre_level(const CapturedFrame &frame) noexcept {
  const int cx = static_cast<int>(frame.width / 2U);
  const int cy = static_cast<int>(frame.height / 2U);
  double sum = 0.0;
  int count = 0;
  for (int y = cy - 4; y <= cy + 4; ++y) {
    for (int x = cx - 4; x <= cx + 4; ++x) {
      for (std::uint32_t c = 0U; c < 3U; ++c) {
        sum += frame.channel(static_cast<std::uint32_t>(x),
                             static_cast<std::uint32_t>(y), c);
        ++count;
      }
    }
  }
  return sum / static_cast<double>(count);
}

bool author_scene(World &world) {
  engine::runtime::Transform wall{};
  wall.position = engine::math::Vec3(0.0F, 0.0F, -4.0F);
  wall.scale = engine::math::Vec3(200.0F, 200.0F, 1.0F);
  const Entity entity = world.create_scene_object(wall);
  engine::runtime::MeshComponent mesh{};
  mesh.meshAssetId = engine::content::make_asset_id_from_path("builtin://cube");
  mesh.materialAssetId =
      engine::content::make_asset_id_from_path(kMaterial.path);
  return (entity != kInvalidEntity) && world.add_mesh_component(entity, mesh);
}

bool add_volume(World &world, float x, const Asset &profile) {
  engine::runtime::Transform at{};
  at.position = engine::math::Vec3(x, 0.0F, 0.0F);
  const Entity entity = world.create_scene_object(at);
  engine::runtime::PostVolumeComponent volume{};
  volume.profileRef = ref_of(profile);
  volume.halfExtents = engine::math::Vec3(1.0F, 1.0F, 1.0F);
  volume.blendDistance = 2.0F;
  return (entity != kInvalidEntity) && world.add_post_volume(entity, volume);
}

Entity add_camera(World &world) {
  const Entity owner = world.create_scene_object(engine::runtime::Transform{});
  engine::runtime::CameraComponent camera{};
  camera.blendSpeed = 1000.0F;
  camera.priority = 10.0F;
  return ((owner != kInvalidEntity) &&
          world.add_camera_component(owner, camera))
             ? owner
             : kInvalidEntity;
}

/// The centre's level with the camera at `x` naming `profile` (none when
/// null); negative without a readback.
double level_at(engine::EnginePipeline &pipeline, World &world, Entity camera,
                float x, const Asset *profile) noexcept {
  engine::runtime::Transform transform{};
  transform.position = engine::math::Vec3(x, 0.0F, 0.0F);
  world.get_camera_component_ptr(camera)->postProfileRef =
      (profile != nullptr) ? ref_of(*profile) : engine::core::AssetRef{};
  CapturedFrame frame{};
  if (!world.add_transform(camera, transform) ||
      !engine::tests::settle_frames(pipeline, 8) ||
      !engine::tests::capture_presented_frame(pipeline, "look_mix.tga",
                                              &frame)) {
    return -1.0;
  }
  return centre_level(frame);
}

int check(const char *name, double level, double expected) noexcept {
  std::printf("post_look_mix_gpu_test: %s -> %.2f (expected %.2f)\n", name,
              level, expected);
  return (std::fabs(level - expected) > kLevelTolerance) ? 1 : 0;
}

int run(engine::EnginePipeline &pipeline, World &world) noexcept {
  using engine::tests::checked;
  checked(engine::core::cvar_set_bool("r_deferred", false), "r_deferred");
  checked(engine::core::cvar_set_string("r_fog_mode", "off"), "r_fog_mode");
  checked(engine::core::cvar_set_bool("r_height_fog", false), "r_height_fog");
  checked(engine::core::cvar_set_bool("r_bloom", false), "r_bloom");
  checked(engine::core::cvar_set_bool("r_fxaa", false), "r_fxaa");
  checked(engine::core::cvar_set_bool("r_auto_exposure", false),
          "r_auto_exposure");
  checked(engine::core::cvar_set_float("r_exposure", 1.0F), "r_exposure");
  const Entity camera = add_camera(world);
  if (!author_scene(world) || (camera == kInvalidEntity)) {
    return 10;
  }
  checked(engine::tests::set_cvar_int("r_tonemap_operator", 3),
          "r_tonemap_operator");
  const double neutral = level_at(pipeline, world, camera, 0.0F, nullptr);
  checked(engine::tests::set_cvar_int("r_tonemap_operator", 1),
          "r_tonemap_operator");
  const double aces = level_at(pipeline, world, camera, 0.0F, nullptr);
  if ((neutral < 0.0) || (aces < 0.0)) {
    std::printf("SKIPPED: the device returned no back-buffer readback\n");
    return 0;
  }
  std::printf("post_look_mix_gpu_test: neutral %.2f, ACES %.2f\n", neutral,
              aces);
  if (std::fabs(neutral - aces) < 20.0) {
    std::fprintf(stderr, "FAIL: the two transforms render alike\n");
    return 11;
  }
  if (!add_volume(world, -kVolumeX, kAces) ||
      !add_volume(world, kVolumeX, kConstant)) {
    return 12;
  }
  int failures =
      check("neutral camera half into an ACES volume",
            level_at(pipeline, world, camera, -kVolumeX - 2.0F, &kPlain),
            0.5 * (neutral + aces));
  failures +=
      check("inverting camera half into a constant volume",
            level_at(pipeline, world, camera, kVolumeX + 2.0F, &kInverted),
            0.5 * ((255.0 - neutral) + kConstantLevel));
  if (failures != 0) {
    std::fprintf(stderr, "FAIL: %d blend(s) did not mix the two looks\n",
                 failures);
    return 13;
  }
  return 0;
}

} // namespace

int main() {
  if (!engine::tests::enter_asset_root() || !write_project_files()) {
    std::fprintf(stderr, "FAIL: could not write the test assets\n");
    remove_project_files();
    return 1;
  }
  const int result =
      engine::tests::run_gpu_scene_test("post_look_mix_gpu_test", &run);
  remove_project_files();
  return result;
}
