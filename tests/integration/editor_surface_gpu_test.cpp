// Verifies on a real render device that a material naming an authored
// surface by its GUID draws through it as the editor cooks, renames and
// moves the surface, and goes on following its cooks where it went
// (#1612, #1614). The driver (editor_surface_gpu_test.cmake) writes
// tests/data/soft_toon.surface into the sample project, not cooked, beside
// a toon material naming it, and points ENGINE_ASSET_PACKER at the build's
// packer, so each cook runs the shader compiler that shipped beside it.
//
// The host draws one sphere with that material, lit from the right and
// level with it, and reads the middle of its shadow side, where the
// surface paints a flat tone of its own. The editor's four steps each
// show there:
//
// - Reimport, the surface's first cook: the blue it is written with.
// - An edit to a red tone, then a rename, which cooks it under its new
//   name: red.
// - A move to another folder, which cooks nothing: red still.
// - An edit to a green tone, then a reimport where it went: green.
//
// Each edit is to the surface's code. The default of a parameter reaches
// the material through the cook's index instead, whatever program draws
// it, so a tone changed there would show under a program left behind.

#include "../gpu_scene_fixture.h"

#include "editor_asset_move.h"
#include "editor_reimport.h"
#include "engine/core/platform.h"

#include "cooked_mesh_project.h"

#include <cmath>
#include <cstdint>
#include <cstdio>
#include <expected>
#include <fstream>
#include <iterator>
#include <memory>
#include <new>
#include <string>

namespace {

using engine::editor::ReimportJob;
using engine::editor::ReimportQueue;
using engine::editor::ReimportState;
using engine::runtime::Entity;
using engine::runtime::kInvalidEntity;
using engine::runtime::World;
using engine::tests::CapturedFrame;

constexpr float kDepth = 2.0F;
constexpr float kRadius = 0.5F;
/// The Camera's default vertical field of view.
constexpr float kFovRadians = 1.0471975512F;
/// Where the shadow side is read: this many radii left of the centre.
constexpr float kShadow = 0.8F;
/// How far, in 8-bit levels, the tone's own channel leads each other one
/// for the sphere to count as drawn in it. A tone's own channel is twice
/// the next one, and the albedo is grey.
constexpr double kTint = 8.0;

const char *const kSurface = "assets/editor_surface_test/fx/soft_toon.surface";
const char *const kRenamed = "assets/editor_surface_test/fx/tinted.surface";
const char *const kMoved = "assets/editor_surface_test/looks/tinted.surface";
const char *const kMaterial = "assets/editor_surface_test/tinted.mat";

/// A shadow tone as the surface's code spells it, a reordering of its
/// parameter's 0.4, 0.5, 1.0, and the channel of a captured frame (blue,
/// green, red) it leads in.
struct Tone final {
  const char *source = nullptr;
  std::uint32_t channel = 0U;
  const char *name = nullptr;
};
constexpr Tone kBlue{"u_shadowTone.xyz", 0U, "blue"};
constexpr Tone kRed{"u_shadowTone.zyx", 2U, "red"};
constexpr Tone kGreen{"u_shadowTone.xzy", 1U, "green"};

bool author_scene(World &world) {
  engine::runtime::Transform transform{};
  transform.position = engine::math::Vec3(0.0F, 0.0F, -kDepth);
  const Entity sphere = world.create_scene_object(transform);
  engine::runtime::MeshComponent mesh{};
  mesh.meshAssetId =
      engine::content::make_asset_id_from_path("builtin://sphere");
  mesh.materialAssetId = engine::content::make_asset_id_from_path(kMaterial);
  const Entity sun = world.create_scene_object();
  engine::runtime::LightComponent light{};
  light.direction = engine::math::Vec3(-1.0F, 0.0F, 0.0F);
  light.intensity = 2.0F;
  return (sphere != kInvalidEntity) && world.add_mesh_component(sphere, mesh) &&
         (sun != kInvalidEntity) && world.add_light_component(sun, light) &&
         engine::tests::look_from(world, engine::math::Vec3(0.0F, 0.0F, 0.0F),
                                  engine::math::Vec3(0.0F, 0.0F, -1.0F));
}

/// Rewrites the surface at `path` from the tone `from` to the tone `to`.
bool retone(const char *path, const Tone &from, const Tone &to) {
  std::ifstream in(path, std::ios::binary);
  std::string text((std::istreambuf_iterator<char>(in)),
                   std::istreambuf_iterator<char>());
  in.close();
  const std::size_t at = text.find(from.source);
  if (at == std::string::npos) {
    return false;
  }
  text.replace(at, std::string(from.source).size(), to.source);
  std::ofstream out(path, std::ios::binary | std::ios::trunc);
  out << text;
  out.close();
  return out.good();
}

/// Cooks the surface at `path` through the editor's queue, drawing frames
/// while it runs as the editor does.
bool reimport(engine::EnginePipeline &pipeline, ReimportQueue &queue,
              const char *path) {
  const auto id = queue.request(path);
  if (!id.has_value()) {
    std::fprintf(stderr, "FAIL: the reimport of %s was refused: %s\n", path,
                 engine::editor::reimport_refusal_text(id.error()));
    return false;
  }
  static_cast<void>(engine::tests::run_frames_until(
      pipeline,
      [&queue]() {
        static_cast<void>(queue.update(engine::core::platform_ticks_ns()));
      },
      [&queue, &id]() {
        const ReimportJob *job = queue.find(*id);
        return (job == nullptr) || (job->state == ReimportState::Succeeded) ||
               (job->state == ReimportState::Failed);
      }));
  const ReimportJob *job = queue.find(*id);
  if ((job == nullptr) || (job->state != ReimportState::Succeeded)) {
    std::fprintf(stderr, "FAIL: the reimport of %s did not succeed: %s\n", path,
                 (job != nullptr) ? job->message : "its job is gone");
    return false;
  }
  return true;
}

/// Moves or renames `from` to `to` as the editor does.
bool move_asset(ReimportQueue &queue, const char *from, const char *to) {
  const auto moved = engine::editor::move_project_asset(queue, from, to);
  if (!moved.has_value()) {
    std::fprintf(stderr, "FAIL: %s did not move to %s: %s\n", from, to,
                 moved.error().message);
    return false;
  }
  return true;
}

/// Runs frames until the shadow side is drawn in `tone`, however many
/// polls the change takes to reach the program, and says what it saw when
/// it never is. One that must stay as it is has first been given the
/// polls that would change it.
bool shows(engine::EnginePipeline &pipeline, const Tone &tone,
           const char *step) {
  double levels[3] = {};
  for (int attempt = 0; attempt < 8; ++attempt) {
    CapturedFrame frame{};
    if (!engine::tests::run_poll_sweeps(pipeline) ||
        !engine::tests::capture_presented_frame(pipeline, "editor_surface.tga",
                                                &frame)) {
      std::fprintf(stderr, "FAIL: no frame after the %s\n", step);
      return false;
    }
    const float halfWidth = kDepth * std::tan(kFovRadians * 0.5F) *
                            static_cast<float>(frame.width) /
                            static_cast<float>(frame.height);
    const auto x = static_cast<std::uint32_t>(
        (0.5F - (0.5F * kShadow * kRadius / halfWidth)) *
        static_cast<float>(frame.width));
    const std::uint32_t y = frame.height / 2U;
    for (std::uint32_t c = 0U; c < 3U; ++c) {
      levels[c] =
          engine::tests::mean_channel(frame, c, x - 2U, y - 2U, x + 3U, y + 3U);
    }
    const double own = levels[tone.channel];
    if ((own >= (levels[(tone.channel + 1U) % 3U] + kTint)) &&
        (own >= (levels[(tone.channel + 2U) % 3U] + kTint))) {
      std::printf("editor_surface_gpu_test: %s after the %s\n", tone.name,
                  step);
      return true;
    }
  }
  std::fprintf(stderr,
               "FAIL: the sphere's shadow side is not %s after the %s: "
               "%.0f/%.0f/%.0f\n",
               tone.name, step, levels[2], levels[1], levels[0]);
  return false;
}

/// The four steps; the exit code of the first that fails.
int run_steps(engine::EnginePipeline &pipeline, ReimportQueue &queue) {
  if (!reimport(pipeline, queue, kSurface) ||
      !shows(pipeline, kBlue, "first cook")) {
    return 11;
  }
  if (!retone(kSurface, kBlue, kRed) ||
      !move_asset(queue, kSurface, kRenamed) ||
      !shows(pipeline, kRed, "rename")) {
    return 12;
  }
  if (!move_asset(queue, kRenamed, kMoved) || !shows(pipeline, kRed, "move")) {
    return 13;
  }
  if (!retone(kMoved, kRed, kGreen) || !reimport(pipeline, queue, kMoved) ||
      !shows(pipeline, kGreen, "reimport where it moved")) {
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
  checked(engine::core::cvar_set_float("r_exposure", 1.0F), "r_exposure");
  std::unique_ptr<ReimportQueue> queue(new (std::nothrow) ReimportQueue());
  if ((queue == nullptr) || !author_scene(world)) {
    std::fprintf(stderr, "FAIL: the scene could not be authored\n");
    return 10;
  }
  CapturedFrame frame{};
  if (!engine::tests::settle_frames(pipeline, 30) ||
      !engine::tests::capture_presented_frame(pipeline, "editor_surface.tga",
                                              &frame)) {
    std::printf("SKIPPED: the device returned no back-buffer readback\n");
    return 0;
  }
  const int result = run_steps(pipeline, *queue);
  queue->finish(engine::editor::kReimportShutdownWaitNs);
  return result;
}

} // namespace

int main() {
  return engine::tests::run_gpu_scene_test("editor_surface_gpu_test", &run);
}
