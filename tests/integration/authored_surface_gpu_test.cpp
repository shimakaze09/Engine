// Verifies on a real render device that a material naming an authored
// surface draws through the program the surface cooked into, not through
// its shading model's preset, and that the editor's hot reload follows a
// recook. The driver (authored_surface_gpu_test.cmake) cooks
// tests/data/soft_toon.surface -- the toon preset's two bands with the
// terminator moved from NdotL 0.25 to 0.6 and a blue shadow tone -- into
// the sample project, beside a toon material that names it, and a second
// toon material naming a surface it leaves uncooked; and it cooks, out of
// the project, the first surface with a warm shadow tone in place of the
// blue and the second as soft_toon; and it writes a third material naming
// the first surface with its terminator parameter moved to NdotL 0.2.
// This host draws the preset's toon_example, which shares their albedo,
// above the three, and reads each across its centre row.
//
// Before the recook:
// - At NdotL 0.45, between the two terminators, the preset is in its lit
//   band and the authored surface in its shadow tone, which is flat with
//   the rest of its shadow side; its lit band is still there, at 0.8.
// - The authored shadow tone is blue, where the preset's is warm.
// - The material whose surface has not cooked draws physically based: its
//   light falls off between 0.8 and 0.45.
// - The material that moves the terminator is lit at 0.45 where the one
//   drawing the surface's default is not: two materials, one surface.
//
// The host then copies the out-of-project cooks over the project's, as a
// recook writes them, and runs frames past the editor's hot reload poll:
// the first material's shadow tone turns warm, the second draws its
// surface's flat blue shadow tone, and the third keeps its terminator
// through the recook, with the warm tone.
//
// Four spheres in a column face the camera, lit by one directional light
// from the right, level with them, so none shades another.

#include "../gpu_scene_fixture.h"

#include <chrono>
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <filesystem>
#include <initializer_list>
#include <iterator>
#include <system_error>
#include <thread>

namespace {

using engine::runtime::Entity;
using engine::runtime::kInvalidEntity;
using engine::runtime::World;
using engine::tests::CapturedFrame;

constexpr float kDepth = 4.0F;
constexpr float kRadius = 0.5F;
/// Each sphere's centre height, top to bottom: the preset, the authored
/// surface, the uncooked one and the tuned one.
constexpr float kRows[] = {1.65F, 0.55F, -0.55F, -1.65F};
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
/// Physically based light falls off between NdotL 0.8 and 0.45 by at
/// least this, summed (Lambert alone loses over a third of it).
constexpr int kGradient = 30;
/// How far one channel leads another for a tone to count as tinted.
constexpr int kTint = 4;
/// Frames run after the recook, each held long enough that the editor's
/// hot reload poll (every 0.25 s of wall time) runs several times.
constexpr int kReloadFrames = 40;
constexpr std::chrono::milliseconds kReloadFramePause{25};

const char *const kPreset = "assets/materials/toon_example.mat";
const char *const kAuthored = "assets/materials/authored_surface_test.mat";
const char *const kLate = "assets/materials/authored_surface_late.mat";
const char *const kTuned = "assets/materials/authored_surface_tuned.mat";

/// The out-of-project cooks and the project's cooked folder they replace,
/// from the driver's arguments.
struct Recook final {
  const char *staged = nullptr;
  const char *cooked = nullptr;
};
Recook g_recook{};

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
  const char *const materials[] = {kPreset, kAuthored, kLate, kTuned};
  for (std::size_t row = 0U; row < std::size(kRows); ++row) {
    if (add_sphere(world, kRows[row], materials[row]) == kInvalidEntity) {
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

Profile profile(const CapturedFrame &frame, float height, const char *name) {
  const Profile p{sample(frame, height, kLit), sample(frame, height, kBetween),
                  sample(frame, height, kShadow)};
  for (const Colour *c : {&p.lit, &p.between, &p.shadow}) {
    std::printf("authored_surface_gpu_test: %s %d/%d/%d\n", name, c->red,
                c->green, c->blue);
  }
  return p;
}

/// Whether `p` reads as soft_toon's two bands with the terminator past
/// NdotL 0.45: shadow there, flat with the deep shadow, and a lit band.
bool past_terminator(const Profile &p) noexcept {
  return (std::abs(p.between.sum() - p.shadow.sum()) <= kFlat) &&
         ((p.lit.sum() - p.between.sum()) >= kBandStep);
}

/// Whether `p` reads as two bands with the terminator below NdotL 0.45:
/// lit there as at 0.8, and clear of the shadow tone.
bool before_terminator(const Profile &p) noexcept {
  return (std::abs(p.lit.sum() - p.between.sum()) <= kFlat) &&
         ((p.between.sum() - p.shadow.sum()) >= kBandStep);
}

int check_before(const CapturedFrame &frame) {
  const Profile preset = profile(frame, kRows[0], "preset");
  const Profile authored = profile(frame, kRows[1], "authored");
  const Profile late = profile(frame, kRows[2], "uncooked");
  const Profile tuned = profile(frame, kRows[3], "tuned");
  if ((preset.between.sum() - preset.shadow.sum()) < kBandStep) {
    std::fprintf(stderr, "FAIL: the preset is not lit at NdotL 0.45\n");
    return 11;
  }
  if (!past_terminator(authored)) {
    std::fprintf(stderr, "FAIL: the authored surface did not draw with its "
                         "own terminator\n");
    return 12;
  }
  if ((authored.shadow.blue - authored.shadow.red) < kTint) {
    std::fprintf(stderr, "FAIL: the authored shadow tone is not blue\n");
    return 13;
  }
  if ((preset.shadow.red - preset.shadow.blue) < kTint) {
    std::fprintf(stderr, "FAIL: the preset's shadow tone is not warm, so "
                         "the blue one proves nothing\n");
    return 14;
  }
  if ((late.lit.sum() - late.between.sum()) < kGradient) {
    std::fprintf(stderr, "FAIL: the material whose surface has not cooked "
                         "does not draw physically based\n");
    return 15;
  }
  if (!before_terminator(tuned) ||
      ((tuned.shadow.blue - tuned.shadow.red) < kTint)) {
    std::fprintf(stderr, "FAIL: the material's terminator parameter did not "
                         "reach the surface\n");
    return 16;
  }
  return 0;
}

int check_after(const CapturedFrame &frame) {
  const Profile authored = profile(frame, kRows[1], "recooked");
  const Profile late = profile(frame, kRows[2], "cooked late");
  const Profile tuned = profile(frame, kRows[3], "tuned, recooked");
  if (!past_terminator(authored) ||
      ((authored.shadow.red - authored.shadow.blue) < kTint)) {
    std::fprintf(stderr, "FAIL: the recooked surface's warm shadow tone did "
                         "not reach its material\n");
    return 21;
  }
  if (!past_terminator(late) ||
      ((late.shadow.blue - late.shadow.red) < kTint)) {
    std::fprintf(stderr, "FAIL: the surface cooked after its material named "
                         "it does not draw\n");
    return 22;
  }
  if (!before_terminator(tuned) ||
      ((tuned.shadow.red - tuned.shadow.blue) < kTint)) {
    std::fprintf(stderr, "FAIL: the terminator parameter did not survive the "
                         "recook\n");
    return 24;
  }
  return 0;
}

/// Copies every file of the out-of-project cook ending in `extension`
/// over the project's.
bool copy_cooked(const char *extension) {
  namespace fs = std::filesystem;
  std::error_code ec;
  for (fs::directory_iterator it(g_recook.staged, ec), end; !ec && (it != end);
       it.increment(ec)) {
    if (it->path().extension() != extension) {
      continue;
    }
    fs::copy_file(it->path(), fs::path(g_recook.cooked) / it->path().filename(),
                  fs::copy_options::overwrite_existing, ec);
    if (ec) {
      return false;
    }
  }
  return !ec;
}

/// Copies the out-of-project cook over the project's, as a recook
/// writes it: every binary, then the index, which a cook writes last.
bool recook() {
  for (const char *extension : {".bin", ".index"}) {
    if (!copy_cooked(extension)) {
      return false;
    }
  }
  return true;
}

/// Runs frames past several hot reload polls.
bool settle_past_reload(engine::EnginePipeline &pipeline) {
  for (int frame = 0; frame < kReloadFrames; ++frame) {
    std::this_thread::sleep_for(kReloadFramePause);
    if (!pipeline.execute_frame()) {
      return false;
    }
  }
  return true;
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
  if (const int result = check_before(frame); result != 0) {
    return result;
  }
  if (!recook()) {
    std::fprintf(stderr, "FAIL: the recook could not be copied in\n");
    return 20;
  }
  if (!settle_past_reload(pipeline) ||
      !engine::tests::capture_presented_frame(
          pipeline, "authored_surface_recooked.tga", &frame)) {
    std::fprintf(stderr, "FAIL: no frame after the recook\n");
    return 23;
  }
  return check_after(frame);
}

} // namespace

int main(int argc, char **argv) {
  if (argc != 3) {
    std::fprintf(stderr, "usage: authored_surface_gpu_host <staged cooked "
                         "folder> <project cooked folder>\n");
    return 9;
  }
  g_recook = Recook{argv[1], argv[2]};
  return engine::tests::run_gpu_scene_test("authored_surface_gpu_test", &run);
}
