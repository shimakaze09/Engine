// Verifies on a real render device how a view's image is finished: the
// neutral display transform maps a mid-grey linear input to the value
// Khronos PBR Neutral defines, and a camera's Post Profile finishes that
// camera's view -- its display transform over the cvar's, then its LUT
// grade at its strength -- while a camera that names none still renders
// as the cvars say.
//
// One unlit surface of linear 0.18 fills the frame, so every pixel of the
// scene target is 0.18 and the centre of the presented frame is what the
// finishing makes of it. With bloom, auto exposure, FXAA and fog off and
// exposure 1, the frame is in turn:
//
// 0. the cvar's ACES, no profile: the baseline a profile-less camera keeps;
// 1. the cvar's neutral, no profile: neutral(0.18) as Khronos defines it;
// 2. a profile of neutral graded half-way by an inverting LUT: 0.5;
// 3. the same profile at full strength: one minus phase 1;
// 4. a second camera, preferred and naming no profile: phase 0 again.
//
// The LUT inverts each channel. Its texels are 255 - 17 i, exact in 8
// bits, and the interpolation of an affine map between them is exact, so
// the graded values carry no LUT error. The profiles, the LUT, the
// material and their sidecars are written into the asset directory before
// bootstrap, where the catalogue finds them.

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

constexpr const char *kMaterialPath = "assets/materials/post_profile_grey.mat";
constexpr const char *kLutPath = "assets/textures/post_profile_invert.tga";
constexpr const char *kHalfPath = "assets/post_profile_half.postprofile";
constexpr const char *kFullPath = "assets/post_profile_full.postprofile";
constexpr const char *kMaterialGuid = "3b0c7f21-5a54-4d0e-9a3c-1f6d2e8b7a01";
constexpr const char *kLutGuid = "6e2d9a14-0c3b-4f57-8e21-9b4a7c3d5e02";
constexpr const char *kHalfGuid = "9a1f3c52-7e64-4b08-a2d9-3c5e7f1b4d03";
constexpr const char *kFullGuid = "c47e2b83-1d95-4a6f-b03e-5d7a9c2e6f04";

/// The linear value of the surface: photographic mid-grey.
constexpr double kMidGrey = 0.18;
/// Cells of the LUT strip: 16, so 256 x 16 texels.
constexpr int kLutCells = 16;
/// Tolerance in 8-bit levels: half a level for the final target's
/// rounding, half a level for the device's pow and filtering arithmetic.
constexpr double kLevelTolerance = 1.0;

bool write_text(const std::string &path, const std::string &text) {
  std::ofstream file(path, std::ios::binary | std::ios::trunc);
  file << text;
  file.close();
  return !file.fail();
}

std::string meta(const char *guid) {
  return std::string("{\"schemaVersion\": 1, \"guid\": \"") + guid + "\"}\n";
}

std::string profile(double strength) {
  return std::string("{\"version\": 1, \"tonemap\": \"neutral\", "
                     "\"exposure\": 1, \"gradingLut\": \"") +
         kLutGuid + "\", \"gradingStrength\": " + std::to_string(strength) +
         "}\n";
}

/// The inverting LUT strip as an uncompressed, top-left-origin TGA.
bool write_lut(const std::string &path) {
  const int width = kLutCells * kLutCells;
  std::vector<std::uint8_t> bytes = {
      0, 0, 2, 0, 0, 0, 0, 0, 0, 0, 0, 0,
      static_cast<std::uint8_t>(width & 0xFF),
      static_cast<std::uint8_t>(width >> 8),
      static_cast<std::uint8_t>(kLutCells), 0, 24, 0x20};
  const int step = 255 / (kLutCells - 1);
  for (int y = 0; y < kLutCells; ++y) {
    for (int x = 0; x < width; ++x) {
      const int r = x % kLutCells;
      const int b = x / kLutCells;
      // TGA stores blue, green, red.
      bytes.push_back(static_cast<std::uint8_t>(255 - step * b));
      bytes.push_back(static_cast<std::uint8_t>(255 - step * y));
      bytes.push_back(static_cast<std::uint8_t>(255 - step * r));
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
  return !ec &&
         write_text(std::string(kMaterialPath) + ".meta", meta(kMaterialGuid)) &&
         write_text(kMaterialPath,
                    "{\"version\":4,\"shadingModel\":\"unlit\","
                    "\"albedo\":[0.18,0.18,0.18]}") &&
         write_text(std::string(kLutPath) + ".meta", meta(kLutGuid)) &&
         write_lut(kLutPath) &&
         write_text(std::string(kHalfPath) + ".meta", meta(kHalfGuid)) &&
         write_text(kHalfPath, profile(0.5)) &&
         write_text(std::string(kFullPath) + ".meta", meta(kFullGuid)) &&
         write_text(kFullPath, profile(1.0));
}

void remove_project_files() {
  std::error_code ec{};
  for (const char *path : {kMaterialPath, kLutPath, kHalfPath, kFullPath}) {
    std::filesystem::remove(path, ec);
    std::filesystem::remove(std::string(path) + ".meta", ec);
  }
}

/// Khronos PBR Neutral, as the specification gives it, on a grey (all
/// three channels equal, so the desaturation step is a no-op).
double neutral(double x) {
  constexpr double kStartCompression = 0.8 - 0.04;
  const double offset = (x < 0.08) ? (x - 6.25 * x * x) : 0.04;
  const double peak = x - offset;
  if (peak < kStartCompression) {
    return peak;
  }
  constexpr double d = 1.0 - kStartCompression;
  return 1.0 - d * d / (peak + d - kStartCompression);
}

double srgb_encode(double linear) {
  return (linear <= 0.0031308) ? (12.92 * linear)
                               : (1.055 * std::pow(linear, 1.0 / 2.4) - 0.055);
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

engine::core::AssetRef ref_of(const char *guid) {
  engine::core::AssetRef ref{};
  static_cast<void>(engine::content::parse_asset_guid(guid, &ref.guid));
  return ref;
}

/// A Camera at the origin looking down -Z at `priority`.
Entity add_camera(World &world, float priority) {
  engine::runtime::Transform transform{};
  const Entity owner = world.create_scene_object(transform);
  engine::runtime::CameraComponent camera{};
  camera.blendSpeed = 1000.0F;
  camera.priority = priority;
  return ((owner != kInvalidEntity) && world.add_camera_component(owner, camera))
             ? owner
             : kInvalidEntity;
}

bool author_scene(World &world) {
  engine::runtime::Transform wall{};
  wall.position = engine::math::Vec3(0.0F, 0.0F, -4.0F);
  wall.scale = engine::math::Vec3(8.0F, 8.0F, 1.0F);
  const Entity entity = world.create_scene_object(wall);
  engine::runtime::MeshComponent mesh{};
  mesh.meshAssetId = engine::content::make_asset_id_from_path("builtin://cube");
  mesh.materialAssetId = engine::content::make_asset_id_from_path(kMaterialPath);
  return (entity != kInvalidEntity) && world.add_mesh_component(entity, mesh);
}

struct Phase final {
  const char *name;
  double expected;
};

/// Settles the frame, reads its centre and compares it with `phase`; a
/// negative expected value only records the level.
int measure(engine::EnginePipeline &pipeline, const Phase &phase,
            double *outLevel) noexcept {
  CapturedFrame frame{};
  if (!engine::tests::settle_frames(pipeline, 8) ||
      !engine::tests::capture_presented_frame(pipeline, "post_profile.tga",
                                              &frame)) {
    return -1;
  }
  *outLevel = centre_level(frame);
  std::printf("post_profile_gpu_test: %s -> %.2f (expected %.2f)\n",
              phase.name, *outLevel, phase.expected);
  return ((phase.expected >= 0.0) &&
          (std::fabs(*outLevel - phase.expected) > kLevelTolerance))
             ? 1
             : 0;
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
  checked(engine::tests::set_cvar_int("r_tonemap_operator", 1),
          "r_tonemap_operator");

  const Entity camera = add_camera(world, 10.0F);
  if (!author_scene(world) || (camera == kInvalidEntity)) {
    return 10;
  }
  const double neutralLevel = 255.0 * srgb_encode(neutral(kMidGrey));
  double aces = 0.0;
  double level = 0.0;
  int failures = 0;
  const int baseline = measure(pipeline, Phase{"ACES cvar", -1.0}, &aces);
  if (baseline < 0) {
    std::printf("SKIPPED: the device returned no back-buffer readback\n");
    return 0;
  }
  checked(engine::tests::set_cvar_int("r_tonemap_operator", 3),
          "r_tonemap_operator");
  failures += (measure(pipeline, Phase{"neutral cvar", neutralLevel},
                       &level) != 0)
                  ? 1
                  : 0;
  if (std::fabs(aces - level) < 20.0) {
    std::fprintf(stderr, "FAIL: ACES and neutral render alike\n");
    ++failures;
  }
  checked(engine::tests::set_cvar_int("r_tonemap_operator", 1),
          "r_tonemap_operator");
  world.get_camera_component_ptr(camera)->postProfileRef = ref_of(kHalfGuid);
  failures +=
      (measure(pipeline, Phase{"profile, half grade", 127.5}, &level) != 0)
          ? 1
          : 0;
  world.get_camera_component_ptr(camera)->postProfileRef = ref_of(kFullGuid);
  failures += (measure(pipeline,
                       Phase{"profile, full grade", 255.0 - neutralLevel},
                       &level) != 0)
                  ? 1
                  : 0;
  if (add_camera(world, 20.0F) == kInvalidEntity) {
    return 11;
  }
  failures += (measure(pipeline, Phase{"preferred camera, no profile", aces},
                       &level) != 0)
                  ? 1
                  : 0;
  if (failures != 0) {
    std::fprintf(stderr, "FAIL: %d phase(s) finished the image wrongly\n",
                 failures);
    return 12;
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
      engine::tests::run_gpu_scene_test("post_profile_gpu_test", &run);
  remove_project_files();
  return result;
}
