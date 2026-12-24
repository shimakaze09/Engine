// Verifies on a real render device that SSAO darkens contact creases and
// leaves open surfaces alone: a unit cube stands on a white floor under a
// uniform white environment (a sky light and no sun, so the ambient term
// SSAO scales is the whole of the lighting). The frame is captured with
// r_ssao off and on, and the darkening SSAO adds is measured at three
// points projected from the scene: the open floor, well away from the
// cube; the cube's open front face, well above the floor; and the floor
// just in front of the face, in the crease. The open points must read as
// SSAO-off does and the crease measurably darker. On the HLSL-family
// shader profiles (spirv, dx, metal) the kernel's basis was built as rows,
// turning the sample hemisphere away from the normal, and the open floor
// darkened more than half as much as the crease.
//
// The crease must also darken evenly: the kernel is turned by a noise that
// repeats every four pixels, and what the blur leaves of it shows as fine
// stripes. An empty floor that reaches the horizon must not change at all.
// Far away one pixel covers more of the floor than the kernel reaches, and
// a sample taken just above the floor used to find the very pixel it was
// taken from in front of it, so that open ground grew darker with distance.
//
// The cube then stands in the light of a sun with no environment, as a
// scene without a Sky Light has it, where the ambient term is a few
// hundredths of what a surface shows: under the default settings the crease
// on the side the sun shines on must darken all the same, or the cube reads
// as floating, and the open points still read as SSAO-off does. Last, the
// share of the occlusion direct light takes (r_ssao_direct) is held to its
// meaning on the light a sun, a point light and a spot light add up to:
// all of it darkens them as much as it darkens ambient light, half of it
// half as much, and a value past either end is that end.

#include "../gpu_scene_fixture.h"

#include "engine/content/asset_identity.h"
#include "engine/math/color_space.h"
#include "engine/math/quat.h"
#include "engine/math/transform.h"
#include "engine/renderer/camera.h"
#include "engine/renderer/command_buffer.h"

#include <algorithm>
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <filesystem>
#include <system_error>

namespace {

using engine::runtime::Entity;
using engine::runtime::kInvalidEntity;
using engine::runtime::World;
using engine::tests::CapturedFrame;

constexpr const char *kEnvironmentPath = "assets/ssao_contact_gpu_white.hdr";
constexpr const char *kMetaPath = "assets/ssao_contact_gpu_white.hdr.meta";
constexpr const char *kEnvironmentGuid = "4b6e9a12-3c5d-47f8-9e21-0a7c5d3f8b16";

bool write_file(const char *path, const void *bytes, std::size_t size) {
  std::FILE *file = nullptr;
#ifdef _WIN32
  if (fopen_s(&file, path, "wb") != 0) {
    file = nullptr;
  }
#else
  file = std::fopen(path, "wb");
#endif
  if (file == nullptr) {
    return false;
  }
  const bool wrote = std::fwrite(bytes, 1U, size, file) == size;
  return (std::fclose(file) == 0) && wrote;
}

/// An 8x4 flat Radiance picture of constant radiance 1 and its sidecar.
bool write_environment() noexcept {
  unsigned char picture[64 + (32 * 4)] = {};
  const char header[] = "#?RADIANCE\nFORMAT=32-bit_rle_rgbe\n\n-Y 4 +X 8\n";
  const std::size_t headerSize = sizeof(header) - 1U;
  for (std::size_t i = 0U; i < headerSize; ++i) {
    picture[i] = static_cast<unsigned char>(header[i]);
  }
  for (std::size_t pixel = 0U; pixel < 32U; ++pixel) {
    unsigned char *rgbe = picture + headerSize + (pixel * 4U);
    rgbe[0] = 128U;
    rgbe[1] = 128U;
    rgbe[2] = 128U;
    rgbe[3] = 129U;
  }
  char meta[128] = {};
  const int metaSize = std::snprintf(
      meta, sizeof(meta), "{\"schemaVersion\": 1, \"guid\": \"%s\"}\n",
      kEnvironmentGuid);
  return write_file(kEnvironmentPath, picture, headerSize + (32U * 4U)) &&
         (metaSize > 0) &&
         write_file(kMetaPath, meta, static_cast<std::size_t>(metaSize));
}

void remove_environment() noexcept {
  std::error_code ec{};
  std::filesystem::remove(kEnvironmentPath, ec);
  std::filesystem::remove(kMetaPath, ec);
}

/// Mean brightness of the (2r+1)^2 block centred on (cx, cy).
double block_level(const CapturedFrame &frame, int cx, int cy, int r) noexcept {
  double sum = 0.0;
  int count = 0;
  for (int y = cy - r; y <= cy + r; ++y) {
    for (int x = cx - r; x <= cx + r; ++x) {
      for (std::uint32_t c = 0U; c < 3U; ++c) {
        sum += frame.channel(static_cast<std::uint32_t>(x),
                             static_cast<std::uint32_t>(y), c);
        ++count;
      }
    }
  }
  return sum / static_cast<double>(count);
}

/// Pixel a world point lands on under the active camera.
bool project(const CapturedFrame &frame, const engine::math::Vec3 &point,
             int *outX, int *outY) noexcept {
  const engine::renderer::CameraState camera =
      engine::renderer::get_active_camera();
  const float aspect =
      static_cast<float>(frame.width) / static_cast<float>(frame.height);
  const engine::math::Mat4 viewProjection = engine::math::mul(
      engine::renderer::camera_projection_matrix(camera, aspect),
      engine::math::look_at(camera.position, camera.target, camera.up));
  const engine::math::Vec4 clip = engine::math::mul(
      viewProjection, engine::math::Vec4(point.x, point.y, point.z, 1.0F));
  if (!(clip.w > 0.0F)) {
    return false;
  }
  const float ndcX = clip.x / clip.w;
  const float ndcY = clip.y / clip.w;
  *outX =
      static_cast<int>((ndcX * 0.5F + 0.5F) * static_cast<float>(frame.width));
  *outY =
      static_cast<int>((0.5F - ndcY * 0.5F) * static_cast<float>(frame.height));
  return (*outX > 8) && (*outY > 8) &&
         (*outX < static_cast<int>(frame.width) - 8) &&
         (*outY < static_cast<int>(frame.height) - 8);
}

struct Region final {
  const char *name;
  engine::math::Vec3 point;
  double darkening = 0.0;
};

/// Where the cube is looked at from, and the point looked at.
constexpr engine::math::Vec3 kEye(0.6F, 1.6F, 3.2F);
constexpr engine::math::Vec3 kLookedAt(0.0F, 0.4F, 0.0F);

/// The point the crease is measured at, on the floor just in front of the
/// cube's front face.
constexpr engine::math::Vec3 kCrease(0.0F, 0.0F, 0.56F);

/// The scene's lamps: the white environment is `sky`'s, and `lamp` takes
/// the point and spot light the last part adds.
struct Lights final {
  Entity sun = kInvalidEntity;
  Entity sky = kInvalidEntity;
  Entity lamp = kInvalidEntity;
};

/// Makes the white environment all the light there is: a Sky Light, and a
/// sun that gives none. False when the World refuses either.
bool add_white_environment(World &world, Lights *lights) noexcept {
  engine::runtime::LightComponent sun{};
  sun.intensity = 0.0F;
  engine::runtime::SkyLightComponent sky{};
  lights->sun = world.create_scene_object();
  lights->sky = world.create_scene_object();
  return (lights->sun != kInvalidEntity) && (lights->sky != kInvalidEntity) &&
         world.add_light_component(lights->sun, sun) &&
         engine::content::parse_asset_ref(kEnvironmentGuid,
                                          &sky.environmentRef) &&
         world.add_sky_light_component(lights->sky, sky);
}

/// Presents the scene as it now stands and reads it back.
bool capture_settled(engine::EnginePipeline &pipeline, const char *path,
                     CapturedFrame *out) noexcept {
  return engine::tests::settle_frames(pipeline, 6) &&
         engine::tests::capture_presented_frame(pipeline, path, out);
}

/// Adds a camera that takes the picture over from the one before it;
/// kInvalidEntity when the World refuses it.
Entity look_instead(World &world, const engine::runtime::Transform &transform,
                    float fovRadians) noexcept {
  engine::runtime::CameraComponent camera{};
  camera.fovRadians = fovRadians;
  camera.farPlane = 200.0F;
  camera.priority = 20.0F;
  camera.blendSpeed = 1000.0F;
  const Entity owner = world.create_scene_object(transform);
  const bool added =
      (owner != kInvalidEntity) && world.add_camera_component(owner, camera);
  return added ? owner : kInvalidEntity;
}

/// How far apart, in levels, the parts of a pattern that repeats every four
/// pixels stand along the lines about (cx, cy): rows, or columns when
/// `upright`. Each pixel counts by its difference from the mean of the four
/// pixels' length around it: that mean has the slope of the picture and
/// nothing of the pattern, so the difference is the pattern alone. Thirty
/// repeats are averaged, in which the rounding to whole levels cancels out.
double pattern_of_four(const CapturedFrame &frame, int cx, int cy,
                       bool upright) noexcept {
  constexpr int kRepeats = 30;
  constexpr int kLines = 8;
  const int along = (upright ? cy : cx) - (2 * kRepeats);
  const int across = (upright ? cx : cy) - (kLines / 2);
  double spread = 0.0;
  for (int line = across; line < across + kLines; ++line) {
    const auto level = [&frame, line, upright](int at) noexcept {
      return static_cast<double>(
          frame.channel(static_cast<std::uint32_t>(upright ? line : at),
                        static_cast<std::uint32_t>(upright ? at : line), 1U));
    };
    double parts[4] = {};
    for (int i = 0; i < 4 * kRepeats; ++i) {
      const int at = along + i;
      const double about = ((level(at - 2) + level(at + 2)) * 0.5) +
                           level(at - 1) + level(at) + level(at + 1);
      parts[i % 4] += (level(at) - (about / 4.0)) / kRepeats;
    }
    const auto [least, most] = std::minmax_element(parts, parts + 4);
    spread += (*most - *least) / kLines;
  }
  return spread;
}

/// Whether the crease in `frame`, which runs along the picture's rows, or
/// along its columns when `upright`, is free of the noise's pattern.
bool crease_is_even(const CapturedFrame &frame, bool upright) noexcept {
  int x = 0;
  int y = 0;
  if (!project(frame, kCrease, &x, &y)) {
    return false;
  }
  const double pattern = pattern_of_four(frame, x, y, upright);
  std::printf("pattern along the crease at (%d, %d): %.3f levels\n", x, y,
              pattern);
  // Rounding leaves under 0.1 of a level. A blur that takes in one row or
  // column of the noise's tile twice leaves 0.7 or more.
  if (pattern > 0.3) {
    std::fprintf(stderr, "FAIL: the crease is striped by %.3f levels\n",
                 pattern);
    return false;
  }
  return true;
}

/// The crease darkens evenly in `level`, the picture that shows it along
/// the rows, and along the columns as a camera lying on its side sees it.
bool check_even_crease(engine::EnginePipeline &pipeline, World &world,
                       const CapturedFrame &level) noexcept {
  engine::runtime::Transform transform{};
  transform.position = kEye;
  if (!crease_is_even(level, false) ||
      !engine::math::look_rotation(engine::math::sub(kLookedAt, kEye),
                                   engine::math::Vec3(1.0F, 0.0F, 0.0F),
                                   &transform.rotation)) {
    return false;
  }
  const engine::runtime::CameraComponent usual{};
  const Entity camera = look_instead(world, transform, usual.fovRadians);
  CapturedFrame upright{};
  return (camera != kInvalidEntity) &&
         capture_settled(pipeline, "ssao_contact_on_upright.tga", &upright) &&
         crease_is_even(upright, true) && world.destroy_entity(camera);
}

/// The most any channel of any pixel differs between two pictures of one
/// size, in levels.
int most_difference(const CapturedFrame &a, const CapturedFrame &b) noexcept {
  int most = 0;
  for (std::size_t i = 0U; i < std::min(a.bgra.size(), b.bgra.size()); ++i) {
    if ((i % 4U) != 3U) {
      most = std::max(most, std::abs(static_cast<int>(a.bgra[i]) - b.bgra[i]));
    }
  }
  return most;
}

/// The level Reinhard and the display encoding show `light` as.
double shown_level(double light) noexcept {
  return 255.0 * engine::math::linear_to_srgb(light / (1.0 + light));
}

/// Stands a camera at a person's height, turned down a little and rolled:
/// the horizon crosses the picture, and the floor leaves it at a slant,
/// where a sample past the edge is easily put above the floor. The camera
/// sees 115 degrees, so that a pixel spans over four thousandths of its
/// distance and a position taken half a pixel off shows.
bool look_over_floor(World &world) noexcept {
  engine::runtime::Transform transform{};
  transform.position = engine::math::Vec3(0.0F, 1.7F, 0.0F);
  transform.rotation =
      engine::math::mul(engine::math::from_axis_angle(
                            engine::math::Vec3(1.0F, 0.0F, 0.0F), -0.35F),
                        engine::math::from_axis_angle(
                            engine::math::Vec3(0.0F, 0.0F, 1.0F), 0.5F));
  return look_instead(world, transform, 2.0F) != kInvalidEntity;
}

/// An empty floor to the horizon under the white environment: SSAO leaves
/// the whole picture as it is.
int check_open_floor(engine::EnginePipeline &pipeline, World &world) noexcept {
  using engine::tests::checked;
  engine::runtime::reset_world(world);
  engine::runtime::Transform floorTransform{};
  floorTransform.scale = engine::math::Vec3(40.0F, 1.0F, 40.0F);
  const Entity floor =
      engine::tests::add_builtin_mesh(world, "builtin://plane", floorTransform,
                                      engine::math::Vec3(1.0F, 1.0F, 1.0F));
  Lights lights{};
  if ((floor == kInvalidEntity) || !add_white_environment(world, &lights) ||
      !look_over_floor(world)) {
    return 16;
  }
  checked(engine::tests::set_cvar_int("r_tonemap_operator", 0),
          "r_tonemap_operator");
  CapturedFrame off{};
  CapturedFrame on{};
  checked(engine::core::cvar_set_bool("r_ssao", false), "r_ssao");
  if (!engine::tests::settle_frames(pipeline, 20) ||
      !capture_settled(pipeline, "ssao_contact_floor_off.tga", &off)) {
    return 17;
  }
  // White sends back all of the environment's light, which is 1.
  int x = 0;
  int y = 0;
  if (!project(off, engine::math::Vec3(0.0F, 0.0F, -20.0F), &x, &y) ||
      (std::fabs(block_level(off, x, y, 2) - shown_level(1.0)) > 2.0)) {
    std::fprintf(stderr, "FAIL: the lit floor is not in the picture\n");
    return 17;
  }
  checked(engine::core::cvar_set_bool("r_ssao", true), "r_ssao");
  if (!capture_settled(pipeline, "ssao_contact_floor_on.tga", &on)) {
    return 17;
  }
  const int most = most_difference(off, on);
  std::printf("floor to the horizon: SSAO moves no pixel by more than %d "
              "level(s)\n",
              most);
  if (most > 1) {
    std::fprintf(stderr, "FAIL: SSAO moved an open floor by %d levels\n", most);
    return 18;
  }
  return 0;
}

/// The linear light at the crease, whose shown levels the Reinhard
/// transform (r_tonemap_operator 0) can be undone on; negative when the
/// crease is off the frame.
double crease_light(const CapturedFrame &frame) noexcept {
  int x = 0;
  int y = 0;
  if (!project(frame, kCrease, &x, &y)) {
    return -1.0;
  }
  const double shown =
      engine::math::srgb_to_linear(block_level(frame, x, y, 2) / 255.0);
  return shown / (1.0 - shown);
}

/// What the crease keeps of its light under SSAO, all light being the
/// white environment's; not positive when a frame could not be read.
double ambient_kept(engine::EnginePipeline &pipeline) noexcept {
  using engine::tests::checked;
  CapturedFrame off{};
  CapturedFrame on{};
  checked(engine::tests::set_cvar_int("r_tonemap_operator", 0),
          "r_tonemap_operator");
  checked(engine::core::cvar_set_bool("r_ssao", false), "r_ssao");
  if (!capture_settled(pipeline, "ssao_contact_ambient_off.tga", &off)) {
    return 0.0;
  }
  checked(engine::core::cvar_set_bool("r_ssao", true), "r_ssao");
  if (!capture_settled(pipeline, "ssao_contact_ambient_on.tga", &on)) {
    return 0.0;
  }
  checked(engine::tests::set_cvar_int("r_tonemap_operator", 1),
          "r_tonemap_operator");
  return crease_light(on) / crease_light(off);
}

/// The environment goes out and a sun shines on the cube's front: the
/// contact on that side shows under the default settings.
int check_sunlit_contact(engine::EnginePipeline &pipeline, World &world,
                         const Lights &lights) noexcept {
  using engine::tests::checked;
  engine::runtime::LightComponent sun{};
  sun.direction = engine::math::Vec3(-0.3F, -1.0F, -0.8F);
  sun.intensity = 1.5F;
  if (!world.remove_sky_light_component(lights.sky) ||
      !world.add_light_component(lights.sun, sun)) {
    return 20;
  }
  CapturedFrame off{};
  CapturedFrame on{};
  checked(engine::core::cvar_set_bool("r_ssao", false), "r_ssao");
  if (!capture_settled(pipeline, "ssao_contact_sun_off.tga", &off)) {
    return 21;
  }
  checked(engine::core::cvar_set_bool("r_ssao", true), "r_ssao");
  if (!capture_settled(pipeline, "ssao_contact_sun_on.tga", &on)) {
    return 21;
  }
  Region regions[] = {
      {"sunlit floor", engine::math::Vec3(-1.4F, 0.0F, 1.2F)},
      {"sunlit face", engine::math::Vec3(0.0F, 0.8F, 0.5F)},
      {"sunlit crease", kCrease},
  };
  for (Region &region : regions) {
    int x = 0;
    int y = 0;
    if (!project(on, region.point, &x, &y)) {
      std::fprintf(stderr, "FAIL: %s is off the frame\n", region.name);
      return 22;
    }
    region.darkening = block_level(off, x, y, 2) - block_level(on, x, y, 2);
    std::printf("%s at (%d, %d): off %.2f, on %.2f, darkening %.2f\n",
                region.name, x, y, block_level(off, x, y, 2),
                block_level(on, x, y, 2), region.darkening);
  }
  if ((std::fabs(regions[0].darkening) > 1.0) ||
      (std::fabs(regions[1].darkening) > 1.0)) {
    std::fprintf(stderr, "FAIL: SSAO darkened an open surface in the sun\n");
    return 23;
  }
  // Taken off the constant ambient term alone, the occlusion moves the
  // crease by one level, which nobody sees; five is a step an eye finds.
  if (regions[2].darkening < 5.0) {
    std::fprintf(stderr,
                 "FAIL: SSAO darkened the sunlit crease by only %.2f levels\n",
                 regions[2].darkening);
    return 24;
  }
  return 0;
}

/// The crease's light in the picture taken with r_ssao_direct at `share`.
double crease_light_at(engine::EnginePipeline &pipeline, float share,
                       const char *path, CapturedFrame *frame) noexcept {
  engine::tests::checked(engine::core::cvar_set_float("r_ssao_direct", share),
                         "r_ssao_direct");
  return capture_settled(pipeline, path, frame) ? crease_light(*frame) : -1.0;
}

/// Holds r_ssao_direct to its meaning under a sun, a point and a spot
/// light at once, `kept` being what ambient light keeps at the crease.
int check_direct_share(engine::EnginePipeline &pipeline, World &world,
                       const Lights &lights, double kept) noexcept {
  using engine::tests::checked;
  // About a third of the light each, and the crease in the middle of the
  // display's range, where a level is the smallest step of light.
  engine::runtime::LightComponent sun{};
  sun.direction = engine::math::Vec3(-0.3F, -1.0F, -0.8F);
  sun.intensity = 0.6F;
  engine::runtime::PointLightComponent point{};
  point.intensity = 0.7F;
  engine::runtime::SpotLightComponent spot{};
  spot.intensity = 0.7F;
  spot.direction = engine::math::Vec3(0.0F, -1.0F, -0.8F);
  if (!world.add_light_component(lights.sun, sun) ||
      !world.add_point_light_component(lights.lamp, point) ||
      !world.add_spot_light_component(lights.lamp, spot)) {
    return 25;
  }
  checked(engine::tests::set_cvar_int("r_tonemap_operator", 0),
          "r_tonemap_operator");
  CapturedFrame none{};
  CapturedFrame half{};
  CapturedFrame all{};
  CapturedFrame past{};
  CapturedFrame off{};
  const double atNone =
      crease_light_at(pipeline, 0.0F, "ssao_contact_share_0.tga", &none);
  const double atHalf =
      crease_light_at(pipeline, 0.5F, "ssao_contact_share_half.tga", &half);
  const double atAll =
      crease_light_at(pipeline, 1.0F, "ssao_contact_share_1.tga", &all);
  const double pastAll =
      crease_light_at(pipeline, 4.0F, "ssao_contact_share_4.tga", &past);
  const double beforeNone =
      crease_light_at(pipeline, -3.0F, "ssao_contact_share_below.tga", &past);
  checked(engine::core::cvar_set_bool("r_ssao", false), "r_ssao");
  const double atOff =
      crease_light_at(pipeline, 1.0F, "ssao_contact_share_off.tga", &off);
  std::printf("crease light: off %.4f; shares 0 %.4f, 0.5 %.4f, 1 %.4f, "
              "4 %.4f, -3 %.4f; kept %.4f of it, %.4f of ambient light\n",
              atOff, atNone, atHalf, atAll, pastAll, beforeNone, atAll / atOff,
              kept);
  if (!(atOff > 0.0) || !(atNone > 0.0) || !(atHalf > 0.0) || !(atAll > 0.0)) {
    return 26;
  }
  // Four pictures enter, each read back to within half a level, which is
  // about a hundredth of the light it shows: 0.035 when all four fall the
  // same way. A lamp the share left out would be off by twice that.
  if (std::fabs((atAll / atOff) - kept) > 0.035) {
    std::fprintf(stderr,
                 "FAIL: the whole share keeps %.4f of the lamps' "
                 "light where ambient light keeps %.4f\n",
                 atAll / atOff, kept);
    return 27;
  }
  const double between = shown_level((atNone + atAll) * 0.5);
  if (std::fabs(shown_level(atHalf) - between) > 1.0) {
    std::fprintf(stderr, "FAIL: half the share shows %.2f, not %.2f\n",
                 shown_level(atHalf), between);
    return 28;
  }
  if ((pastAll != atAll) || (beforeNone != atNone)) {
    std::fprintf(stderr, "FAIL: a share past an end is not that end\n");
    return 29;
  }
  return 0;
}

int run(engine::EnginePipeline &pipeline, World &world) noexcept {
  using engine::tests::capture_presented_frame;
  using engine::tests::checked;
  using engine::tests::settle_frames;

  checked(engine::core::cvar_set_string("r_fog_mode", "off"), "r_fog_mode");
  checked(engine::core::cvar_set_bool("r_height_fog", false), "r_height_fog");
  checked(engine::core::cvar_set_bool("r_bloom", false), "r_bloom");
  checked(engine::core::cvar_set_bool("r_fxaa", false), "r_fxaa");

  engine::runtime::Transform floorTransform{};
  engine::runtime::Transform cubeTransform{};
  cubeTransform.position = engine::math::Vec3(0.0F, 0.5F, 0.0F);
  const Entity floor =
      engine::tests::add_builtin_mesh(world, "builtin://plane", floorTransform,
                                      engine::math::Vec3(1.0F, 1.0F, 1.0F));
  const Entity cube =
      engine::tests::add_builtin_mesh(world, "builtin://cube", cubeTransform,
                                      engine::math::Vec3(1.0F, 1.0F, 1.0F));
  Lights lights{};
  if ((floor == kInvalidEntity) || (cube == kInvalidEntity) ||
      !add_white_environment(world, &lights) ||
      !engine::tests::look_from(world, kEye, kLookedAt)) {
    return 10;
  }

  CapturedFrame off{};
  CapturedFrame on{};
  checked(engine::core::cvar_set_bool("r_ssao", false), "r_ssao");
  if (!settle_frames(pipeline, 20) ||
      !capture_presented_frame(pipeline, "ssao_contact_off.tga", &off)) {
    std::printf("SKIPPED: the device returned no back-buffer readback\n");
    return 0;
  }
  checked(engine::core::cvar_set_bool("r_ssao", true), "r_ssao");
  if (!settle_frames(pipeline, 20) ||
      !capture_presented_frame(pipeline, "ssao_contact_on.tga", &on)) {
    return 11;
  }

  Region regions[] = {
      {"open floor", engine::math::Vec3(-1.4F, 0.0F, 1.2F)},
      {"open face", engine::math::Vec3(0.0F, 0.8F, 0.5F)},
      {"crease", kCrease},
  };
  for (Region &region : regions) {
    int x = 0;
    int y = 0;
    if (!project(on, region.point, &x, &y)) {
      std::fprintf(stderr, "FAIL: %s is off the frame\n", region.name);
      return 12;
    }
    region.darkening = block_level(off, x, y, 2) - block_level(on, x, y, 2);
    std::printf("%s at (%d, %d): off %.2f, on %.2f, darkening %.2f\n",
                region.name, x, y, block_level(off, x, y, 2),
                block_level(on, x, y, 2), region.darkening);
  }
  // Nothing occludes an open point within the kernel radius, so SSAO must
  // leave it as it was: one level covers readback rounding.
  for (int i = 0; i < 2; ++i) {
    if (std::fabs(regions[i].darkening) > 1.0) {
      std::fprintf(stderr, "FAIL: SSAO darkened the %s by %.2f levels\n",
                   regions[i].name, regions[i].darkening);
      return 13;
    }
  }
  // The crease is half enclosed by the cube's face. Four levels is well
  // clear of the open points' rounding and under the darkening the
  // kernel produces there (6.8 on lavapipe).
  if (regions[2].darkening < 4.0) {
    std::fprintf(stderr, "FAIL: SSAO darkened the crease by only %.2f levels\n",
                 regions[2].darkening);
    return 14;
  }
  if (!check_even_crease(pipeline, world, on)) {
    return 15;
  }

  engine::runtime::Transform lampTransform{};
  lampTransform.position = engine::math::Vec3(0.0F, 2.0F, 2.2F);
  lights.lamp = world.create_scene_object(lampTransform);
  const double kept = ambient_kept(pipeline);
  if ((lights.lamp == kInvalidEntity) || !(kept > 0.0)) {
    return 19;
  }
  const int sunlit = check_sunlit_contact(pipeline, world, lights);
  const int share = (sunlit != 0)
                        ? sunlit
                        : check_direct_share(pipeline, world, lights, kept);
  return (share != 0) ? share : check_open_floor(pipeline, world);
}

} // namespace

int main() {
  if (!engine::tests::enter_asset_root() || !write_environment()) {
    std::fprintf(stderr, "FAIL: could not write the environment map\n");
    remove_environment();
    return 1;
  }
  const int result =
      engine::tests::run_gpu_scene_test("ssao_contact_gpu_test", &run);
  remove_environment();
  return result;
}
