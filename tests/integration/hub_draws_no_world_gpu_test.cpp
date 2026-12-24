// Verifies the project hub loads only what it shows, through the editor's
// real bridge on SDL's dummy video driver and the GPU tier's device: with
// no project open the Game view never renders the world, and the renderer
// makes none of its programs, targets, shadow maps or environment bakes,
// so the hub's frames are the editor's UI over a cleared back buffer. A
// project opened in the same process does render its Game view and does
// hold textures, so the checks are not passing on a renderer that renders
// nothing; that control is why this is a GPU test, needing the cooked
// shaders and a device that runs them.

#include "../asset_root.h"
#include "command_buffer_test_hooks.h"
#include "engine/engine.h"
#include "engine/project.h"
#include "engine/renderer/command_buffer.h"
#include "engine/renderer/render_device.h"

#include <cstdint>
#include <cstdio>
#include <string>

namespace {

using engine::renderer::RenderViewId;

int g_failures = 0;

void check(bool ok, const char *what) noexcept {
  if (!ok) {
    std::fprintf(stderr, "FAIL: %s\n", what);
    ++g_failures;
  }
}

/// What a run left of the Game view and the device before shutting down.
struct GameView final {
  std::uint64_t frames = 0U;
  std::uint32_t textures = 0U;
  std::uint32_t peakPasses = 0U;
};

/// Boots the editor on `config`, runs three frames and shuts down. False
/// when it does not boot or run.
bool open_and_run(const engine::EngineConfig &config, GameView *out) noexcept {
  if (!engine::bootstrap(config)) {
    return false;
  }
  const engine::RunResult result = engine::run(3U);
  out->frames = engine::renderer::render_view_frame_count(RenderViewId::Game);
  const engine::renderer::RenderDevice *dev = engine::renderer::render_device();
  if ((dev != nullptr) && (dev->debug_stats != nullptr)) {
    const engine::renderer::DeviceDebugStats stats = dev->debug_stats();
    out->textures = stats.liveTextures;
    out->peakPasses = stats.peakFramePasses;
  }
  engine::shutdown();
  return result == engine::RunResult::Stopped;
}

} // namespace

int main() {
  if (!engine::tests::enter_asset_root()) {
    std::fprintf(stderr, "FAIL: bundled assets not found\n");
    return 1;
  }

  engine::EngineConfig hub{};
  engine::configure_without_project(&hub);
  GameView hubView{};
  check(open_and_run(hub, &hubView), "the editor runs on the hub");
  check(hubView.frames == 0U, "the hub's Game view renders no world");
  check(hubView.textures == 0U,
        "the hub's renderer makes no textures: no targets, maps or bakes");
  check(hubView.peakPasses <= 1U,
        "a hub frame opens only the back buffer's clear");

  engine::ProjectStorage storage{};
  engine::EngineConfig project{};
  const std::string sample = engine::tests::sample_project_path();
  check(engine::open_project(sample.c_str(), &storage, &project).has_value(),
        "the sample project opens");
  GameView projectView{};
  check(open_and_run(project, &projectView),
        "the editor runs on the sample project");
  check((projectView.frames > 0U) && (projectView.textures > 0U),
        "a project's Game view renders its world and holds its textures");

  if (g_failures != 0) {
    std::fprintf(stderr, "hub_draws_no_world_gpu_test: %d failure(s)\n",
                 g_failures);
    return 1;
  }
  std::printf("hub_draws_no_world_gpu_test: passed\n");
  return 0;
}
