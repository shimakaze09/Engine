// Verifies on the real render device that compiled pipelines outlive the run
// that needed them (render_device_bgfx_pipeline_cache.cpp): five runs of the
// engine over one per-user folder draw one scene. The first compiles every
// pipeline, and the file it leaves names the driver this machine has. The
// second compiles none, and draws the same image to the byte. With
// r_pipeline_cache off the third compiles them all and leaves the file alone.
// With one kept pipeline damaged the fourth compiles that one again, and with
// the file another driver version's the fifth compiles them all.
// pipeline_compiles says so in each. A backend that keeps none is a stated
// skip.

#include "../environment.h"
#include "../gpu_frame_capture.h"
#include "../gpu_scene_fixture.h"
#include "../user_data_folder.h"
#include "engine/core/console.h"
#include "engine/core/file_read.h"
#include "engine/core/platform.h"
#include "engine/renderer/command_buffer.h"
#include "engine/renderer/render_device.h"
#include "pipeline_cache.h"

#include <cstddef>
#include <cstdint>
#include <cstdio>
#include <cstring>
#include <filesystem>
#include <fstream>
#include <iterator>
#include <string>
#include <system_error>
#include <utility>

namespace {

namespace fs = std::filesystem;
using engine::runtime::Entity;
using engine::runtime::kInvalidEntity;
using engine::runtime::World;

/// What one run of the engine did; `drawn` stays false when this machine's
/// device cannot show anything, which the run then said.
struct Run final {
  bool drawn = false;
  std::uint32_t compiled = 0U;
  std::uint32_t reused = 0U;
  engine::tests::CapturedFrame picture{};
};
Run g_run{};

/// A sun, a camera and four cubes on a floor.
bool author_scene(World &world) noexcept {
  engine::runtime::LightComponent sun{};
  sun.direction = engine::math::Vec3(0.3F, -1.0F, 0.2F);
  const Entity light = world.create_scene_object();
  bool made =
      (light != kInvalidEntity) && world.add_light_component(light, sun) &&
      engine::tests::look_from(world, engine::math::Vec3(0.0F, 4.0F, 8.0F),
                               engine::math::Vec3(0.0F, 0.5F, 0.0F)) &&
      (engine::tests::add_builtin_mesh(
           world, "builtin://plane",
           engine::tests::framed_floor_transform(20.0F),
           engine::math::Vec3(0.4F, 0.4F, 0.4F)) != kInvalidEntity);
  for (int i = 0; i < 4; ++i) {
    engine::runtime::Transform transform{};
    transform.position =
        engine::math::Vec3(static_cast<float>(i) * 1.6F - 2.4F, 1.0F, 0.0F);
    const engine::math::Vec3 albedo(0.2F + 0.2F * static_cast<float>(i), 0.3F,
                                    0.9F - 0.2F * static_cast<float>(i));
    made = made &&
           (engine::tests::add_builtin_mesh(world, "builtin://cube", transform,
                                            albedo) != kInvalidEntity);
  }
  return made;
}

/// Draws the scene and leaves in g_run what that took and how it looks.
int draw_scene(engine::EnginePipeline &pipeline, World &world) noexcept {
  const char *backend = engine::renderer::render_device()->name;
  if ((std::strcmp(backend, "bgfx/Vulkan") != 0) &&
      (std::strcmp(backend, "bgfx/Direct3D 12") != 0)) {
    std::printf("SKIPPED: the %s backend keeps no pipelines\n", backend);
    return 0;
  }
  if (!author_scene(world) || !engine::tests::settle_frames(pipeline, 4) ||
      !engine::tests::capture_presented_frame(
          pipeline, "pipeline_cache_gpu.tga", &g_run.picture)) {
    std::fprintf(stderr, "FAIL: the scene was not drawn\n");
    return 10;
  }
  const engine::renderer::RendererFrameStats stats =
      engine::renderer::renderer_get_last_frame_stats();
  g_run.compiled = stats.pipelinesCompiled;
  g_run.reused = stats.pipelinesReused;
  engine::core::ConsoleResult said{};
  if (!engine::core::console_execute("pipeline_compiles", &said) || !said.ok ||
      (said.integer != static_cast<std::int64_t>(g_run.compiled))) {
    std::fprintf(stderr, "FAIL: pipeline_compiles answers something else\n");
    return 17;
  }
  g_run.drawn = true;
  return 0;
}

/// Starts the engine, draws the scene and shuts it down. The fixture's or
/// draw_scene's exit code, 0 for a run that drew or was skipped.
int run_engine(const char *which, Run *out) {
  g_run = Run{};
  const int result =
      engine::tests::run_gpu_scene_test("pipeline_cache_gpu_test", &draw_scene);
  *out = std::move(g_run);
  std::printf("%s: %u pipelines compiled, %u reused\n", which, out->compiled,
              out->reused);
  return result;
}

/// Whether anything is to be seen: some pixel is far from the first one.
bool shows_something(const engine::tests::CapturedFrame &picture) noexcept {
  for (std::uint32_t y = 0U; y < picture.height; ++y) {
    for (std::uint32_t x = 0U; x < picture.width; ++x) {
      const int difference = static_cast<int>(picture.channel(x, y, 1U)) -
                             static_cast<int>(picture.channel(0U, 0U, 1U));
      if ((difference > 32) || (difference < -32)) {
        return true;
      }
    }
  }
  return false;
}

/// The one file in the folder the pipelines are kept in; empty when there is
/// none or more.
fs::path pipeline_file() {
  fs::path found{};
  std::error_code ec{};
  int files = 0;
  for (const fs::directory_entry &entry : fs::directory_iterator(
           engine::tests::user_data_dir() / "pipelines", ec)) {
    found = entry.path();
    ++files;
  }
  return (files == 1) ? found : fs::path{};
}

std::string file_bytes(const fs::path &path) {
  std::ifstream file(path, std::ios::binary);
  return std::string(std::istreambuf_iterator<char>(file), {});
}

bool put_file(const fs::path &path, const std::string &bytes) {
  std::ofstream file(path, std::ios::binary | std::ios::trunc);
  file.write(bytes.data(), static_cast<std::streamsize>(bytes.size()));
  file.close();
  return !file.fail();
}

/// Where a file of pipelines names its owner (pipeline_cache.cpp has the
/// layout).
constexpr std::size_t kOwnerAt = 24U;

/// Whether the file `bytes` names a graphics card, and the driver this
/// machine has for it.
bool names_this_driver(const std::string &bytes) {
  engine::renderer::PipelineCacheOwner owner{};
  if (bytes.size() < (kOwnerAt + sizeof(owner))) {
    return false;
  }
  std::memcpy(&owner, bytes.data() + kOwnerAt, sizeof(owner));
  return (owner.vendorId != 0U) && (owner.idVersion != 0U) &&
         (owner.driverVersion == engine::core::platform_gpu_driver_version(
                                     owner.vendorId, owner.deviceId));
}

/// The pipelines of `bytes`, a file of them, as the version of the driver
/// after this one would have kept them: its owner names that version, and the
/// hash over the head and the records agrees. Empty when `bytes` is laid out
/// otherwise.
std::string of_another_driver(std::string bytes) {
  constexpr std::size_t kHashAt = 8U;
  constexpr std::size_t kHashedFrom = 16U;
  constexpr std::size_t kCountAt = 20U;
  constexpr std::size_t kRecordSize = 24U;
  engine::renderer::PipelineCacheOwner owner{};
  constexpr std::size_t kHeaderSize = kOwnerAt + sizeof(owner);
  std::uint32_t count = 0U;
  if ((bytes.size() < kHeaderSize) || (bytes.rfind("ENGPIPES", 0U) != 0U)) {
    return {};
  }
  std::memcpy(&count, bytes.data() + kCountAt, sizeof(count));
  const std::size_t hashed = kHeaderSize + (count * kRecordSize) - kHashedFrom;
  if ((kHashedFrom + hashed) > bytes.size()) {
    return {};
  }
  const auto hash_of_index = [&bytes, hashed]() noexcept {
    return engine::core::bytes_fingerprint(bytes.data() + kHashedFrom, hashed)
        .hash;
  };
  std::uint64_t hash = 0U;
  std::memcpy(&hash, bytes.data() + kHashAt, sizeof(hash));
  if (hash != hash_of_index()) {
    return {};
  }
  std::memcpy(&owner, bytes.data() + kOwnerAt, sizeof(owner));
  owner.driverVersion += 1U;
  std::memcpy(bytes.data() + kOwnerAt, &owner, sizeof(owner));
  hash = hash_of_index();
  std::memcpy(bytes.data() + kHashAt, &hash, sizeof(hash));
  return bytes;
}

/// Whether `run` compiled and reused as many pipelines as said, and drew
/// what `first` drew: on one device one scene is one image, whoever compiled
/// its pipelines, so not a byte may differ.
bool did(const Run &run, std::uint32_t compiled, std::uint32_t reused,
         const Run &first, const char *what) {
  if ((run.compiled != compiled) || (run.reused != reused)) {
    std::fprintf(stderr, "FAIL: %s: %u compiled and %u reused, not %u and %u\n",
                 what, run.compiled, run.reused, compiled, reused);
    return false;
  }
  if ((run.picture.width != first.picture.width) ||
      (run.picture.bgra != first.picture.bgra)) {
    std::fprintf(stderr, "FAIL: %s: the image is not the first run's\n", what);
    return false;
  }
  return true;
}

/// Damages the last byte of the kept file: one pipeline's, the last.
bool damage(const fs::path &path) {
  std::string bytes = file_bytes(path);
  if (bytes.empty()) {
    return false;
  }
  bytes.back() = static_cast<char>(bytes.back() ^ 0x10);
  return put_file(path, bytes);
}

int check_runs() {
  Run first{};
  int result = run_engine("first run", &first);
  if ((result != 0) || !first.drawn) {
    return result;
  }
  const std::uint32_t all = first.compiled;
  const fs::path file = pipeline_file();
  if ((all < 2U) || (first.reused != 0U) || !shows_something(first.picture) ||
      file.empty()) {
    std::fprintf(stderr, "FAIL: the first run draws, compiles its pipelines "
                         "and keeps them in one file\n");
    return 11;
  }
  if (!names_this_driver(file_bytes(file))) {
    std::fprintf(stderr, "FAIL: the file names the card and its driver\n");
    return 18;
  }

  Run next{};
  result = run_engine("second run", &next);
  if ((result != 0) || !did(next, 0U, all, first, "the second run")) {
    return (result != 0) ? result : 12;
  }

  const std::string kept = file_bytes(file);
  if (!engine::tests::set_environment("ENGINE_CVAR_r_pipeline_cache", "0")) {
    return 19;
  }
  result = run_engine("switched off", &next);
  if ((result != 0) ||
      !did(next, all, 0U, first, "a run with r_pipeline_cache off") ||
      !engine::tests::set_environment("ENGINE_CVAR_r_pipeline_cache", "") ||
      (file_bytes(file) != kept)) {
    std::fprintf(stderr, "FAIL: r_pipeline_cache off leaves the file alone\n");
    return (result != 0) ? result : 20;
  }

  if (!damage(file)) {
    return 13;
  }
  result = run_engine("one damaged", &next);
  if ((result != 0) ||
      !did(next, 1U, all - 1U, first, "a run with one damaged pipeline")) {
    return (result != 0) ? result : 14;
  }

  const std::string theirs = of_another_driver(file_bytes(file));
  if (theirs.empty() || !put_file(file, theirs)) {
    std::fprintf(stderr, "FAIL: the kept file is not laid out as known\n");
    return 15;
  }
  result = run_engine("another driver", &next);
  if ((result != 0) ||
      !did(next, all, 0U, first, "a run after a driver update")) {
    return (result != 0) ? result : 16;
  }
  return 0;
}

} // namespace

int main() {
  engine::tests::UserDataFolder user;
  if (!user.use_empty("pipeline_cache_gpu_user")) {
    std::fprintf(stderr, "FAIL: no per-user folder of the test's own\n");
    return 9;
  }
  return check_runs();
}
