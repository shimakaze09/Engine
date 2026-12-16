// Verifies the loading screen a project opens behind, through the editor's
// real bridge on SDL's dummy video driver (bgfx's Noop renderer, as
// engine_integration_renderer_backend_failure runs): bootstrap and the
// pipeline name Starting audio, Indexing assets, Loading materials and
// Opening the scene, once each and in that order, before the first frame;
// the screens the editor presents for them are what reveal the window, so
// it is showing by the time the scene opens. The hub opens no project: it
// names the stages but materials, presents no screen, and its window waits
// for its own frames.

#include "../asset_root.h"
#include "engine/core/platform.h"
#include "engine/engine.h"
#include "engine/project.h"
#include "engine/runtime/editor_bridge.h"
#include "engine/runtime/loading_progress.h"

#include <cstddef>
#include <cstdio>
#include <initializer_list>
#include <string>

namespace {

using engine::runtime::LoadingStage;

constexpr std::size_t kMaxStages = 8U;

/// The editor's bridge, and a copy of it whose present_loading records
/// each stage, and whether the window was showing, after the editor
/// presents it.
const engine::runtime::EditorBridge *g_editor = nullptr;
engine::runtime::EditorBridge g_recording{};
LoadingStage g_stages[kMaxStages] = {};
bool g_revealed[kMaxStages] = {};
std::size_t g_count = 0U;
int g_failures = 0;

void record(LoadingStage stage) noexcept {
  g_editor->present_loading(stage);
  if (g_count < kMaxStages) {
    g_stages[g_count] = stage;
    g_revealed[g_count] = engine::core::platform_window_revealed();
  }
  ++g_count;
}

void check(bool ok, const char *what) noexcept {
  if (!ok) {
    std::fprintf(stderr, "FAIL: %s\n", what);
    ++g_failures;
  }
}

/// Boots the editor on `config`, runs two frames and shuts down, recording
/// the stages it names. False when it does not boot or run.
bool open_and_run(const engine::EngineConfig &config) noexcept {
  g_count = 0U;
  if (!engine::bootstrap(config)) {
    return false;
  }
  const engine::RunResult result = engine::run(2U);
  engine::shutdown();
  return result == engine::RunResult::Stopped;
}

bool stages_are(std::initializer_list<LoadingStage> expected) noexcept {
  if (g_count != expected.size()) {
    return false;
  }
  std::size_t i = 0U;
  for (const LoadingStage stage : expected) {
    if (g_stages[i++] != stage) {
      return false;
    }
  }
  return true;
}

void check_project() noexcept {
  engine::ProjectStorage storage{};
  engine::EngineConfig config{};
  const std::string sample = engine::tests::sample_project_path();
  check(engine::open_project(sample.c_str(), &storage, &config).has_value(),
        "the sample project opens");
  check(open_and_run(config), "the editor runs on the sample project");
  check(stages_are({LoadingStage::Audio, LoadingStage::Assets,
                    LoadingStage::Materials, LoadingStage::Scene}),
        "a project names audio, assets, materials and the scene, in order");
  check((g_count == 4U) && !g_revealed[0] && g_revealed[1] && g_revealed[3],
        "the loading screens reveal the window before the scene opens");
}

void check_hub() noexcept {
  engine::EngineConfig config{};
  engine::configure_without_project(&config);
  check(open_and_run(config), "the editor runs on the hub");
  check(stages_are(
            {LoadingStage::Audio, LoadingStage::Assets, LoadingStage::Scene}),
        "the hub names audio, assets and the scene, and no materials");
  check((g_count == 3U) && !g_revealed[2],
        "the hub presents no loading screen");
}

} // namespace

int main() {
  if (!engine::tests::enter_asset_root()) {
    std::fprintf(stderr, "FAIL: bundled assets not found\n");
    return 1;
  }
  g_editor = engine::runtime::editor_bridge();
  if ((g_editor == nullptr) || (g_editor->present_loading == nullptr)) {
    std::fprintf(stderr, "FAIL: the editor registers no loading screen\n");
    return 2;
  }
  g_recording = *g_editor;
  g_recording.present_loading = &record;
  engine::runtime::set_editor_bridge(&g_recording);

  check_project();
  check_hub();

  engine::runtime::set_editor_bridge(g_editor);
  if (g_failures != 0) {
    std::fprintf(stderr, "project_loading_screen_test: %d failure(s)\n",
                 g_failures);
    return 1;
  }
  std::printf("project_loading_screen_test: passed\n");
  return 0;
}
