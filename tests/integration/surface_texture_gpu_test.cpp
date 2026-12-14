// Verifies on a real render device that an authored surface's texture
// parameters (#1488) sample the textures its materials name, on the units
// the surface cook gave them. The driver (surface_texture_gpu_test.cmake)
// cooks tests/data/ramp_toon.surface, whose light is the albedo times a
// ramp texture looked up by N.L times a tint texture, into the sample
// project. This host writes a red, a blue and a green image there, and
// four white materials naming the surface: one whose ramp is the red
// image, one whose ramp is the blue, one naming no texture, and one whose
// tint is the green. Four spheres in a column face the camera, lit from
// the right, and each is read on its lit side:
// - the red-ramp sphere reads red and the blue-ramp one blue, so two
//   materials naming different ramps draw differently;
// - the sphere naming none reads neutral, both textures sampling the
//   renderer's white fallback;
// - the green-tint sphere reads green, so the second texture's unit is its
//   own, not the first's.

#include "../gpu_scene_fixture.h"

#include <cmath>
#include <cstdio>
#include <filesystem>
#include <iterator>
#include <string>
#include <system_error>

namespace {

using engine::runtime::Entity;
using engine::runtime::kInvalidEntity;
using engine::runtime::World;
using engine::tests::CapturedFrame;

constexpr const char *kDir = "assets/surface_texture_test/";
constexpr const char *kSurfaceGuid = "8d2f4b6a-1c3e-4a5b-9d7f-0e2c4a6b8d1f";

/// One image: its file, identity and colour.
struct Image final {
  const char *file;
  const char *guid;
  unsigned char red;
  unsigned char green;
  unsigned char blue;
};
constexpr Image kImages[] = {
    {"red.tga", "4b6d8f0a-2c4e-4a6b-8d0f-1a3c5e7b9d2f", 255U, 0U, 0U},
    {"blue.tga", "5c7e9a1b-3d5f-4b7c-9e1a-2b4d6f8c0e3a", 0U, 0U, 255U},
    {"green.tga", "6d8f0b2c-4e6a-4c8d-af2b-3c5e7a9d1f4b", 0U, 255U, 0U}};

/// One material: its file, identity and "parameters" member.
struct Material final {
  const char *file;
  const char *guid;
  std::string parameters;
};

const Material kMaterials[] = {
    {"red_ramp.mat", "7e9a1c3d-5f7b-4d9e-b13c-4d6f8b0e2a5c",
     std::string("{\"s_ramp\":\"") + kImages[0].guid + "\"}"},
    {"blue_ramp.mat", "8f0b2d4e-6a8c-4e0f-824d-5e7a9c1f3b6d",
     std::string("{\"s_ramp\":\"") + kImages[1].guid + "\"}"},
    {"no_textures.mat", "9a1c3e5f-7b9d-4f1a-935e-6f8b0d2a4c7e", "{}"},
    {"green_tint.mat", "0b2d4f6a-8c0e-4a2b-a46f-7a9c1e3b5d8f",
     std::string("{\"s_tint\":\"") + kImages[2].guid + "\"}"}};

constexpr float kDepth = 4.0F;
constexpr float kRadius = 0.5F;
/// Each sphere's centre height, top to bottom, in kMaterials' order.
constexpr float kRows[] = {1.65F, 0.55F, -0.55F, -1.65F};
/// The Camera's default vertical field of view.
constexpr float kFovRadians = 1.0471975512F;
/// Where each sphere is read: 0.8 radii right of its centre, its lit side.
constexpr float kLit = 0.8F;

// 8-bit levels.
/// A tinted sphere's colour reaches at least this on its own channel.
constexpr int kLitLevel = 40;
/// A neutral sphere's channels sit within this of each other.
constexpr int kNeutral = 6;

std::string path_of(const char *file) { return std::string(kDir) + file; }

bool write_bytes(const std::string &path, const void *bytes, std::size_t size) {
  std::FILE *file = nullptr;
#ifdef _WIN32
  if (fopen_s(&file, path.c_str(), "wb") != 0) {
    file = nullptr;
  }
#else
  file = std::fopen(path.c_str(), "wb");
#endif
  if (file == nullptr) {
    return false;
  }
  const bool wrote = std::fwrite(bytes, 1U, size, file) == size;
  return (std::fclose(file) == 0) && wrote;
}

bool write_text(const std::string &path, const std::string &text) {
  return write_bytes(path, text.data(), text.size());
}

std::string meta(const char *guid) {
  return std::string("{\"schemaVersion\": 1, \"guid\": \"") + guid + "\"}\n";
}

/// A 2 x 1 uncompressed true-colour TGA of `image`'s colour.
bool write_image(const Image &image) {
  // Header: no image id or colour map, type 2, 2 x 1 at 24 bits; then each
  // texel's blue, green and red.
  const unsigned char tga[18 + 6] = {
      0U,         0U,          2U,        0U,         0U,          0U,
      0U,         0U,          0U,        0U,         0U,          0U,
      2U,         0U,          1U,        0U,         24U,         0U,
      image.blue, image.green, image.red, image.blue, image.green, image.red};
  return write_bytes(path_of(image.file), tga, sizeof(tga));
}

bool write_project_files() {
  std::error_code ec{};
  std::filesystem::create_directories(kDir, ec);
  bool wrote = !ec;
  for (const Image &image : kImages) {
    wrote = wrote && write_image(image) &&
            write_text(path_of(image.file) + ".meta", meta(image.guid));
  }
  for (const Material &material : kMaterials) {
    wrote = wrote &&
            write_text(path_of(material.file),
                       std::string("{\"version\":4,\"shadingModel\":\"toon\","
                                   "\"albedo\":[1,1,1],\"roughness\":1,"
                                   "\"metallic\":0,\"program\":\"") +
                           kSurfaceGuid +
                           "\",\"parameters\":" + material.parameters + "}") &&
            write_text(path_of(material.file) + ".meta", meta(material.guid));
  }
  return wrote;
}

void remove_project_files() {
  std::error_code ec{};
  for (const Image &image : kImages) {
    std::filesystem::remove(path_of(image.file), ec);
    std::filesystem::remove(path_of(image.file) + ".meta", ec);
  }
  for (const Material &material : kMaterials) {
    std::filesystem::remove(path_of(material.file), ec);
    std::filesystem::remove(path_of(material.file) + ".meta", ec);
  }
}

bool author_scene(World &world) {
  for (std::size_t row = 0U; row < std::size(kRows); ++row) {
    engine::runtime::Transform transform{};
    transform.position = engine::math::Vec3(0.0F, kRows[row], -kDepth);
    const Entity sphere = world.create_scene_object(transform);
    engine::runtime::MeshComponent mesh{};
    mesh.meshAssetId =
        engine::content::make_asset_id_from_path("builtin://sphere");
    mesh.materialAssetId = engine::content::make_asset_id_from_path(
        path_of(kMaterials[row].file).c_str());
    if ((sphere == kInvalidEntity) || !world.add_mesh_component(sphere, mesh)) {
      return false;
    }
  }
  const Entity sun = world.create_scene_object();
  engine::runtime::LightComponent light{};
  // Travelling along -X: from the right, level with the spheres.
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
};

/// The colour on the lit side of the sphere at `height`, printed as
/// `name`.
Colour sample(const CapturedFrame &frame, float height, const char *name) {
  const float tanHalf = std::tan(kFovRadians * 0.5F);
  const float aspect =
      static_cast<float>(frame.width) / static_cast<float>(frame.height);
  const float ndcX = (kLit * kRadius) / (kDepth * tanHalf * aspect);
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
  const Colour colour{channels[2] / 9, channels[1] / 9, channels[0] / 9};
  std::printf("surface_texture_gpu_test: %s %d/%d/%d\n", name, colour.red,
              colour.green, colour.blue);
  return colour;
}

/// Whether `own` is at least kLitLevel and both others under a quarter of
/// it: they hold the ambient term alone, which the textures do not tint.
bool only(int own, int other, int third) noexcept {
  return (own >= kLitLevel) && ((other * 4) < own) && ((third * 4) < own);
}

int check(const CapturedFrame &frame) {
  const Colour red = sample(frame, kRows[0], "red ramp");
  const Colour blue = sample(frame, kRows[1], "blue ramp");
  const Colour none = sample(frame, kRows[2], "no textures");
  const Colour green = sample(frame, kRows[3], "green tint");
  if (!only(red.red, red.green, red.blue)) {
    std::fprintf(stderr, "FAIL: the red ramp does not reach its surface\n");
    return 11;
  }
  if (!only(blue.blue, blue.red, blue.green)) {
    std::fprintf(stderr, "FAIL: the blue ramp does not reach its surface\n");
    return 12;
  }
  if ((none.red < kLitLevel) || (std::abs(none.red - none.green) > kNeutral) ||
      (std::abs(none.red - none.blue) > kNeutral)) {
    std::fprintf(stderr, "FAIL: a texture no material names does not sample "
                         "white\n");
    return 13;
  }
  if (!only(green.green, green.red, green.blue)) {
    std::fprintf(stderr, "FAIL: the second texture does not sample its own "
                         "unit\n");
    return 14;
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
      !engine::tests::capture_presented_frame(pipeline, "surface_texture.tga",
                                              &frame)) {
    std::printf("SKIPPED: the device returned no back-buffer readback\n");
    return 0;
  }
  return check(frame);
}

} // namespace

int main() {
  if (!engine::tests::enter_asset_root() || !write_project_files()) {
    std::fprintf(stderr, "FAIL: could not write the test assets\n");
    remove_project_files();
    return 1;
  }
  const int result =
      engine::tests::run_gpu_scene_test("surface_texture_gpu_test", &run);
  remove_project_files();
  return result;
}
