// Watches a player start on the real render device, reading back every
// frame its window shows (startup_hold.h). The window stays black, the mix
// silent and the simulation at its start until one frame shows the whole
// scene after its first step, and a run limited to a number of frames shows
// that many:
// - with app.startup_hold at 0, the control, the first frame shows the scene;
// - a scene of one cube, for which nothing loads, waits for its pipelines;
// - a boot scene whose script loads another one is never seen. That one has
//   four reflection probes, an entity whose script is missing, and a script
//   that plays a sound and adds a see-through cube beside the scene's: the
//   first picture has both cubes, and every probe is captured. The same with
//   r_pipeline_warmup off, when no pipeline is waited for;
// - the sample's first picture (assets/coin_run.scene) has every mesh and
//   looks like the next one.
// But for the run without the warm-up, every kind of draw is ready before the
// first picture, and nothing shown later makes a pipeline, on the backends
// that count theirs.

#include "../asset_root.h"
#include "../environment.h"
#include "../gpu_frame_capture.h"
#include "../test_harness.h"
#include "../user_data_folder.h"
#include "audio_test_hooks.h"
#include "engine/content/asset_identity.h"
#include "engine/core/engine_stats.h"
#include "engine/core/simulation_clock.h"
#include "engine/engine.h"
#include "engine/engine_config.h"
#include "engine/math/vec3.h"
#include "engine/renderer/reflection_probes.h"
#include "engine/renderer/render_device.h"
#include "engine/runtime/engine_pipeline.h"
#include "engine/runtime/scene_serializer.h"
#include "engine/runtime/sim_control.h"
#include "engine/runtime/world.h"

#include <cstddef>
#include <cstdint>
#include <cstdio>
#include <cstring>
#include <filesystem>
#include <fstream>
#include <initializer_list>
#include <memory>
#include <new>
#include <string>
#include <system_error>
#include <utility>
#include <vector>

namespace {

using engine::math::Vec3;
using engine::runtime::Entity;
using engine::runtime::kInvalidEntity;
using engine::runtime::World;
using engine::tests::CapturedFrame;

constexpr const char *kStillScene = "player_first_frame_still.scene";
constexpr const char *kBootScene = "player_first_frame_boot.scene";
constexpr const char *kBootScript = "player_first_frame_boot.lua";
constexpr const char *kGameScene = "player_first_frame_game.scene";
constexpr const char *kGameScript = "player_first_frame_game.lua";
constexpr const char *kMissingScript = "player_first_frame_missing.lua";
constexpr const char *kSampleScene = "assets/coin_run.scene";

/// Opens the scene the game begins with.
constexpr const char *kBootSource =
    "local M = {}\n"
    "function M.on_begin_play(self)\n"
    "    engine.load_scene('player_first_frame_game.scene')\n"
    "end\n"
    "return M\n";

/// Puts a see-through twin of the scene's cube to the right of it and plays
/// a sound.
constexpr const char *kGameSource =
    "local M = {}\n"
    "function M.on_begin_play(self)\n"
    "    local twin = engine.clone_entity(engine.find_entity_by_name('Cube'))\n"
    "    engine.set_position(twin, 1.2, 0, 0)\n"
    "    engine.set_opacity(twin, 0.7)\n"
    "    engine.play_sound(engine.load_sound('assets/sounds/pickup.wav'))\n"
    "end\n"
    "return M\n";

/// A run whose scene never shows ends after this many frames; it is not a
/// duration.
constexpr std::size_t kMostFrames = 2000U;
/// Fewest colours a picture of the sample may hold. A black one holds one;
/// see coin_run_acceptance_test.cpp for what the scene holds.
constexpr std::size_t kMinRenderedColours = 256U;

engine::tests::TestContext g_tests;

/// One frame of a run and what the window showed of it.
struct Frame final {
  /// The simulation's tick, the pipelines the device had made and whether
  /// the warm-up had drawn every kind, the scene's meshes were loaded and its
  /// probes captured, once the frame had ended.
  std::uint64_t tick = 0U;
  std::uint32_t pipelines = 0U;
  bool kindsReady = false;
  bool meshesReady = false;
  bool probesReady = false;
  /// The loudest sample of the 10 ms of sound mixed after it.
  float peak = 0.0F;
  /// From here on what its picture holds, 0 for one that did not come back:
  /// colours, pixels that are green, and red ones in either half.
  std::size_t colours = 0U;
  std::size_t green = 0U;
  std::size_t redLeft = 0U;
  std::size_t redRight = 0U;
};

/// A player's run from its first frame to its last.
struct Run final {
  /// Names the run's pictures. No two runs share a name: on Direct3D 12 the
  /// last picture asked of a run is written by the next one (#1665).
  const char *name = "";
  /// The worker threads the engine is given; 0 for as many as it picks.
  std::uint32_t workers = 0U;
  bool drawn = false;
  /// Whether the device tells how many pipelines it made.
  bool counted = false;
  std::vector<Frame> frames;
  /// The first frame whose picture was not black, that picture and the next.
  std::size_t shown = 0U;
  CapturedFrame first;
  CapturedFrame second;
};

std::string picture_path(const Run &run, std::size_t frame) {
  return std::string("player_first_frame_") + run.name + "_" +
         std::to_string(frame) + ".tga";
}

/// Whether one channel stands out from both others by a wide margin.
bool stands_out(const CapturedFrame &picture, std::uint32_t x, std::uint32_t y,
                std::uint32_t channel) noexcept {
  const int value = picture.channel(x, y, channel);
  return (value > (picture.channel(x, y, (channel + 1U) % 3U) + 40)) &&
         (value > (picture.channel(x, y, (channel + 2U) % 3U) + 40));
}

void look_at(const CapturedFrame &picture, Frame *frame) {
  frame->colours = engine::tests::distinct_colours(picture);
  for (std::uint32_t y = 0U; y < picture.height; ++y) {
    for (std::uint32_t x = 0U; x < picture.width; ++x) {
      frame->green += stands_out(picture, x, y, 1U) ? 1U : 0U;
      if (stands_out(picture, x, y, 2U)) {
        ++((x < (picture.width / 2U)) ? frame->redLeft : frame->redRight);
      }
    }
  }
}

/// Whether no colour channel of any pixel is lit.
bool is_black(const CapturedFrame &picture) noexcept {
  for (std::size_t i = 0U; i < picture.bgra.size(); ++i) {
    if (((i % 4U) != 3U) && (picture.bgra[i] != 0U)) {
      return false;
    }
  }
  return true;
}

/// Takes in the pictures that have come back since the last call, which
/// come in order; `*landed` counts them. The files of the first two that are
/// not black stay, for a failed check to be looked into.
void take_pictures(Run &run, std::size_t *landed) {
  while (*landed < run.frames.size()) {
    const std::string path = picture_path(run, *landed);
    CapturedFrame picture{};
    if (!engine::tests::load_captured_tga(path.c_str(), &picture)) {
      return;
    }
    look_at(picture, &run.frames[*landed]);
    if ((run.shown == *landed) && is_black(picture)) {
      ++run.shown;
    }
    if (run.shown == *landed) {
      run.first = std::move(picture);
    } else if ((run.shown + 1U) == *landed) {
      run.second = std::move(picture);
    } else {
      std::error_code ec{};
      std::filesystem::remove(path, ec);
    }
    ++*landed;
  }
}

/// The pipelines the device has made so far, whoever compiled them.
std::uint32_t pipelines_made(const engine::renderer::RenderDevice &device) {
  const engine::renderer::DeviceDebugStats stats = device.debug_stats();
  return stats.pipelinesCompiled + stats.pipelinesReused;
}

/// Runs an initialized player to its end, which its frame limit brings.
void watch(engine::EnginePipeline &pipeline,
           const engine::renderer::RenderDevice &device, Run *run) {
  run->counted = (std::strcmp(device.name, "bgfx/Vulkan") == 0) ||
                 (std::strcmp(device.name, "bgfx/Direct3D 12") == 0);
  std::size_t landed = 0U;
  bool more = true;
  while (more && (run->frames.size() < kMostFrames)) {
    if (!engine::renderer::render_device_bgfx_request_screenshot(
            picture_path(*run, run->frames.size()).c_str())) {
      return;
    }
    more = pipeline.execute_frame();
    Frame frame{};
    frame.tick = engine::runtime::simulated_tick();
    frame.pipelines = pipelines_made(device);
    frame.kindsReady = engine::core::get_engine_stats().drawKindsSettled;
    const engine::MeshReadiness meshes = pipeline.mesh_readiness();
    frame.meshesReady = meshes.ready == meshes.meshComponents;
    frame.probesReady = !engine::renderer::reflection_probe_capture_pending();
    static_cast<void>(engine::audio::audio_mix_null_device(480U, &frame.peak));
    run->frames.push_back(frame);
    take_pictures(*run, &landed);
  }
  run->drawn = !more && !pipeline.had_fatal_error();
}

/// Starts a player on `scene`, whose window shows `shownFrames` frames, and
/// shuts the engine down. Each frame plays `frameSeconds`, or what the clock
/// says when that is negative. False, with a SKIPPED: line, on a machine
/// that draws nothing; a failure is a failed check.
bool run_player(const char *scene, std::uint32_t shownFrames,
                double frameSeconds, Run *run) {
  engine::EngineConfig config{};
  config.core.workerThreads = run->workers;
  config.core.platform.width = 640;
  config.core.platform.height = 360;
  config.editorScenePath = scene;
  config.playerMode = true;
  config.audioNullDevice = true;
  if (!engine::bootstrap(config)) {
    g_tests.fail("the engine starts");
    return true;
  }
  const engine::renderer::RenderDevice *device =
      engine::renderer::render_device();
  const bool draws = (device != nullptr) && device->caps.cookedPrograms &&
                     (device->debug_stats != nullptr);
  if (draws) {
    engine::EnginePipeline pipeline;
    if (pipeline.initialize(shownFrames) &&
        ((frameSeconds < 0.0) ||
         pipeline.set_frame_delta_override(frameSeconds))) {
      watch(pipeline, *device, run);
    }
    pipeline.teardown();
    g_tests.check(run->drawn, "the run ends at its frame limit");
  } else {
    g_tests.skip("no render device with cooked programs");
  }
  engine::shutdown();
  return draws;
}

bool add_probes(World &world, std::size_t count) {
  for (std::size_t i = 0U; i < count; ++i) {
    engine::runtime::Transform at{};
    at.position = Vec3(2.0F * static_cast<float>(i), 0.0F, 2.0F);
    const Entity probe = world.create_scene_object(at);
    if ((probe == kInvalidEntity) ||
        !world.add_reflection_probe_component(
            probe, engine::runtime::ReflectionProbeComponent{})) {
      return false;
    }
  }
  return true;
}

bool add_scripted(World &world, const char *script) {
  engine::runtime::ScriptComponent runs{};
  std::snprintf(runs.behaviours[0].scriptPath,
                sizeof(runs.behaviours[0].scriptPath), "%s", script);
  const Entity entity = world.create_scene_object();
  return (entity != kInvalidEntity) && world.add_script_component(entity, runs);
}

/// Writes a scene of one cube of `albedo` left of the middle, a sun, a
/// camera before them, `probes` reflection probes and an entity for each of
/// `scripts`.
bool write_scene(const char *path, const Vec3 &albedo, std::size_t probes,
                 std::initializer_list<const char *> scripts) {
  const std::unique_ptr<World> world(new (std::nothrow) World());
  if (world == nullptr) {
    return false;
  }
  engine::runtime::Transform at{};
  at.position = Vec3(-1.2F, 0.0F, 0.0F);
  const Entity cube = world->create_scene_object(at);
  at.position = Vec3(0.0F, 0.0F, 4.0F);
  const Entity camera = world->create_scene_object(at);
  const Entity sun = world->create_scene_object();

  engine::runtime::NameComponent name{};
  std::snprintf(name.name, sizeof(name.name), "Cube");
  engine::runtime::MeshComponent mesh{};
  mesh.meshRef = engine::content::asset_ref_primary(
      engine::content::builtin_asset_guid("builtin://cube"));
  mesh.albedo = albedo;
  mesh.roughness = 0.9F;
  engine::runtime::LightComponent light{};
  light.direction = Vec3(-0.2F, -0.4F, -1.0F);
  for (const char *script : scripts) {
    if (!add_scripted(*world, script)) {
      return false;
    }
  }
  return (cube != kInvalidEntity) && world->add_name_component(cube, name) &&
         world->add_mesh_component(cube, mesh) && (camera != kInvalidEntity) &&
         world->add_camera_component(camera,
                                     engine::runtime::CameraComponent{}) &&
         (sun != kInvalidEntity) && world->add_light_component(sun, light) &&
         add_probes(*world, probes) &&
         engine::runtime::save_scene(*world, path);
}

bool write_text(const char *path, const char *text) {
  std::ofstream file(path, std::ios::binary | std::ios::trunc);
  file << text;
  file.close();
  return !file.fail();
}

bool write_game() {
  return write_text(kBootScript, kBootSource) &&
         write_text(kGameScript, kGameSource) &&
         write_scene(kStillScene, Vec3(1.0F, 0.0F, 0.0F), 0U, {}) &&
         write_scene(kBootScene, Vec3(0.0F, 1.0F, 0.0F), 0U, {kBootScript}) &&
         write_scene(kGameScene, Vec3(1.0F, 0.0F, 0.0F), 4U,
                     {kGameScript, kMissingScript});
}

/// Removes the game's files and the pictures of its runs, which all begin
/// with the test's name.
void remove_files() {
  std::error_code ec{};
  std::vector<std::filesystem::path> files;
  const std::filesystem::directory_iterator end{};
  for (std::filesystem::directory_iterator it(".", ec); !ec && (it != end);
       it.increment(ec)) {
    if (it->path().filename().string().rfind("player_first_frame_", 0U) == 0U) {
      files.push_back(it->path());
    }
  }
  for (const std::filesystem::path &file : files) {
    std::filesystem::remove(file, ec);
  }
}

/// One check of a run, which a failure names.
void check(const Run &run, bool passed, const char *what) {
  g_tests.check(passed, (std::string(run.name) + ": " + what).c_str());
}

/// The control: a start that is not held shows the boot scene.
bool check_not_held() {
  Run run{};
  run.name = "control";
  if (!engine::tests::set_environment("ENGINE_CVAR_app_startup_hold", "0") ||
      !run_player(kBootScene, 8U, -1.0, &run)) {
    return false;
  }
  check(run, (run.frames.size() == 8U) && (run.frames[0].green > 1000U),
        "with app.startup_hold at 0 the first frame shows the scene the "
        "player starts with");
  return true;
}

/// What every held start owes: `shownFrames` frames from the first picture
/// on, and before it neither a step nor a sound. False when the run has not
/// a frame on either side to look at.
bool check_held_start(const Run &run, std::size_t shownFrames) {
  const std::vector<Frame> &frames = run.frames;
  std::printf("%s: %zu frames behind a black window, then %zu\n", run.name,
              run.shown, frames.size() - run.shown);
  check(run, (run.shown > 0U) && ((run.shown + shownFrames) == frames.size()),
        "some frames are held back, and the frame limit counts the others");
  if ((run.shown == 0U) || (run.shown >= frames.size())) {
    return false;
  }
  bool stands = true;
  bool silent = true;
  for (std::size_t i = 0U; i < run.shown; ++i) {
    stands = (frames[i].tick == 0U) && stands;
    // The mix runs on from the end of the last held frame.
    silent = ((frames[i].peak == 0.0F) || (i == (run.shown - 1U))) && silent;
  }
  check(run, stands, "nothing is simulated behind the black window");
  check(run, silent, "nothing is heard behind it");
  check(run, frames[run.shown].tick == 1U,
        "the first picture follows the first step");
  return true;
}

/// With the warm-up on, nothing is left to compile once a scene shows.
void check_warmed(const Run &run) {
  const Frame &before = run.frames[run.shown - 1U];
  const std::uint32_t made = run.frames.back().pipelines;
  std::printf("%s: %u pipelines before the first picture, %u at the end\n",
              run.name, before.pipelines, made);
  check(run, before.kindsReady,
        "every kind of draw is ready before the first picture");
  check(run,
        !run.counted || ((before.pipelines > 0U) && (before.pipelines == made)),
        "nothing shown later makes a pipeline");
}

/// A scene that has only its pipelines to wait for.
void check_still(const Run &run) {
  if (check_held_start(run, 8U)) {
    check_warmed(run);
    check(run, run.frames[run.shown].redLeft > 1000U,
          "the first picture has the scene's cube");
  }
}

/// The boot scene's game, whose first picture is the second scene's.
void check_redirected(const Run &run, bool warmed) {
  if (!check_held_start(run, 8U)) {
    return;
  }
  if (warmed) {
    check_warmed(run);
  }
  std::size_t green = 0U;
  for (const Frame &frame : run.frames) {
    green += frame.green;
  }
  check(run, green == 0U, "the scene the player starts with is never seen");
  const Frame &first = run.frames[run.shown];
  check(run, first.peak > 0.0F,
        "what a start hook plays is heard with the first picture");
  // One is captured a frame. The frame that swaps the scene in knows none of
  // its probes yet, so the picture's own frame is asked as well.
  check(run, run.frames[run.shown - 1U].probesReady && first.probesReady,
        "every probe is captured before the first picture");
  char what[128] = {};
  std::snprintf(what, sizeof(what),
                "the first picture has the second scene's cube (%zu pixels) "
                "and the one its script adds (%zu)",
                first.redLeft, first.redRight);
  check(run, (first.redLeft > 1000U) && (first.redRight > 1000U), what);
}

/// The sample, of which a second is played.
void check_sample(const Run &run) {
  if (!check_held_start(run, 60U)) {
    return;
  }
  check_warmed(run);
  const Frame &first = run.frames[run.shown];
  check(run, run.frames[run.shown - 1U].meshesReady,
        "every mesh is loaded before the first picture");
  check(run, first.peak > 0.0F,
        "what a start hook plays is heard with the first picture");
  const double difference = engine::tests::mean_abs_difference(
      run.first, run.second, 0U, 0U, run.first.width, run.first.height);
  std::printf("%s: the first picture has %zu colours and differs from the next "
              "by %.3f levels\n",
              run.name, first.colours, difference);
  check(run, first.colours >= kMinRenderedColours,
        "the first picture is a rendered one");
  // One step apart, the scene has moved by 0.01 levels (GTX 980, Vulkan).
  check(run, difference < 1.0, "the first picture looks like the next one");
}

/// Every run, from the control on; stops at a machine that draws nothing.
void check_starts() {
  if (!check_not_held()) {
    return;
  }
  // Far more than any machine needs: what is checked is that the hold ends
  // because the scene is ready. Without vsync no frame is worth one step by
  // its length alone.
  using engine::tests::set_environment;
  if (!set_environment("ENGINE_CVAR_app_startup_hold", "600") ||
      !set_environment("ENGINE_CVAR_r_vsync", "0")) {
    g_tests.fail("the limit is set");
    return;
  }
  Run still{};
  still.name = "still";
  still.workers = 1U;
  static_cast<void>(run_player(kStillScene, 8U, -1.0, &still));
  check_still(still);
  Run redirected{};
  redirected.name = "redirected";
  static_cast<void>(run_player(kBootScene, 8U, -1.0, &redirected));
  check_redirected(redirected, true);
  if (!set_environment("ENGINE_CVAR_r_pipeline_warmup", "0")) {
    g_tests.fail("the warm-up is turned off");
    return;
  }
  Run unwarmed{};
  unwarmed.name = "unwarmed";
  static_cast<void>(run_player(kBootScene, 8U, -1.0, &unwarmed));
  check_redirected(unwarmed, false);
  if (!set_environment("ENGINE_CVAR_r_pipeline_warmup", "")) {
    g_tests.fail("the warm-up is turned on again");
    return;
  }
  Run sample{};
  sample.name = "sample";
  static_cast<void>(
      run_player(kSampleScene, 60U, engine::core::kFixedDeltaSeconds, &sample));
  check_sample(sample);
}

} // namespace

int main() {
  engine::tests::UserDataFolder user;
  if (!user.use_empty("player_first_frame_gpu_user") ||
      !engine::tests::enter_asset_root()) {
    g_tests.fail("the test has a folder of its own and the sample");
    return g_tests.finish("player_first_frame_gpu");
  }
  remove_files(); // what a run that failed left
  if (write_game()) {
    check_starts();
  } else {
    g_tests.fail("the test's game is written");
  }
  const int result = g_tests.finish("player_first_frame_gpu");
  if (result == 0) {
    remove_files();
  }
  return result;
}
