// Verifies the splash a project opens behind, through the editor's real
// bridge on SDL's dummy video driver (bgfx's Noop renderer, as
// engine_integration_renderer_backend_failure runs): bootstrap and the
// pipeline name Starting audio, Indexing assets, Loading materials and
// Opening the scene, once each and in that order, before the first frame,
// each drawn on the splash while the main window stays hidden. Naming
// Indexing assets, the editor notes what the project's folder holds. The splash
// stays over the editor's first two frames; the third ends it, and the
// main window is revealed by the frames after it. The hub opens no
// project: it names the stages but materials, shows no splash, and its
// window is revealed by its own first frames.
// What the splash leaves behind it: on a first launch, with no layout
// stored, the main window is as large as it was created and the default
// layout's panels have their share of it. A project opened after the hub,
// whose run stores a window size and no panels, opens at that size with its
// panels' share of that. A run that ends on the splash stores no layout.
// Every run here keeps its per-user data in a folder of the suite's own.

#if defined(__clang__) && (defined(__x86_64__) || defined(__i386__)) &&        \
    !defined(__PRFCHWINTRIN_H)
#define __PRFCHWINTRIN_H // NOLINT(bugprone-reserved-identifier)
#endif

#include "imgui.h"
#include "imgui_internal.h"

#include "../asset_root.h"
#include "../user_data_folder.h"
#include "editor_layout.h"
#include "editor_session.h"
#include "engine/core/platform.h"
#include "engine/engine.h"
#include "engine/project.h"
#include "engine/runtime/editor_bridge.h"
#include "engine/runtime/loading_progress.h"

#include <cmath>
#include <cstddef>
#include <cstdint>
#include <cstdio>
#include <filesystem>
#include <initializer_list>
#include <string>
#include <system_error>

namespace {

namespace fs = std::filesystem;
using engine::runtime::LoadingStage;

constexpr std::size_t kMaxStages = 8U;

/// The editor's bridge, and a copy of it whose present_loading records
/// each stage, and whether the window was showing, after the editor
/// presents it.
const engine::runtime::EditorBridge *g_editor = nullptr;
engine::runtime::EditorBridge g_recording{};
LoadingStage g_stages[kMaxStages] = {};
bool g_revealed[kMaxStages] = {};
bool g_splash[kMaxStages] = {};
/// Whether the editor knew what the project's folder held once it had named
/// the stage that catalogues it.
bool g_folderNoted = false;
/// The window and the Entities panel as a run of the editor left them,
/// before shutting down.
bool g_endRevealed = false;
bool g_endSplash = false;
engine::core::WindowGeometry g_endWindow{};
float g_endEntitiesWidth = 0.0F;
std::size_t g_count = 0U;
int g_failures = 0;

void record(LoadingStage stage) noexcept {
  g_editor->present_loading(stage);
  if (stage == LoadingStage::Assets) {
    g_folderNoted =
        engine::editor::editor_session().assetRefresh.taken.has_value();
  }
  if (g_count < kMaxStages) {
    g_stages[g_count] = stage;
    g_revealed[g_count] = engine::core::platform_window_revealed();
    g_splash[g_count] = engine::core::platform_splash_shown();
  }
  ++g_count;
}

void check(bool ok, const char *what) noexcept {
  if (!ok) {
    std::fprintf(stderr, "FAIL: %s\n", what);
    ++g_failures;
  }
}

bool layout_stored() {
  char path[1024] = {};
  std::error_code error{};
  return engine::editor::editor_layout_path(path, sizeof(path)) &&
         fs::exists(path, error);
}

/// Deletes the per-user data, so the next run is a first launch.
bool forget_layout() {
  std::error_code error{};
  fs::remove_all(engine::tests::user_data_dir(), error);
  return !error && !layout_stored();
}

/// Boots the editor on `config`, runs `frames` frames and shuts down,
/// recording the stages it names and the window it ended on. False when it
/// does not boot or run.
bool open_and_run(const engine::EngineConfig &config,
                  std::uint32_t frames) noexcept {
  g_count = 0U;
  if (!engine::bootstrap(config)) {
    return false;
  }
  const engine::RunResult result = engine::run(frames);
  g_endRevealed = engine::core::platform_window_revealed();
  g_endSplash = engine::core::platform_splash_shown();
  g_endWindow = engine::core::WindowGeometry{};
  static_cast<void>(engine::core::platform_window_geometry(&g_endWindow));
  const ImGuiWindow *entities = ImGui::FindWindowByName("Entities");
  g_endEntitiesWidth = (entities != nullptr) ? entities->Size.x : 0.0F;
  engine::shutdown();
  return result == engine::RunResult::Stopped;
}

bool ended_at(int width, int height) noexcept {
  return (g_endWindow.width == width) && (g_endWindow.height == height);
}

/// Whether the Entities panel ended with the fifth of the window's width the
/// default layout gives it. The separator beside it, a few pixels, comes off
/// the width before it is shared, which is well under a hundredth of it.
bool entities_has_its_share() noexcept {
  const float share =
      g_endEntitiesWidth / static_cast<float>(g_endWindow.width);
  return std::fabs(share - 0.2F) < 0.01F;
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

/// The sample project in a window the dummy driver's 1024 x 768 display
/// holds whole, so its size is never fitted.
bool open_sample(engine::ProjectStorage *storage,
                 engine::EngineConfig *config) noexcept {
  const std::string sample = engine::tests::sample_project_path();
  const bool opened =
      engine::open_project(sample.c_str(), storage, config).has_value();
  config->core.platform.width = 1000;
  config->core.platform.height = 700;
  return opened;
}

void check_project() noexcept {
  engine::ProjectStorage storage{};
  engine::EngineConfig config{};
  check(open_sample(&storage, &config), "the sample project opens");
  check(forget_layout(), "no layout is stored");
  check(open_and_run(config, 2U), "the editor runs on the sample project");
  check(stages_are({LoadingStage::Audio, LoadingStage::Assets,
                    LoadingStage::Materials, LoadingStage::Scene}),
        "a project names audio, assets, materials and the scene, in order");
  check(g_folderNoted, "the editor notes the project's files before they are "
                       "catalogued");
  bool onSplash = (g_count == 4U);
  for (std::size_t i = 0U; onSplash && (i < g_count); ++i) {
    onSplash = g_splash[i] && !g_revealed[i];
  }
  check(onSplash, "each stage is drawn on the splash, the main window hidden");
  check(g_endSplash && !g_endRevealed,
        "the splash stays over the editor's first two frames");
  check(!layout_stored(), "a run that ends on the splash stores no layout");
  check(forget_layout(), "no layout is stored again");
  check(open_and_run(config, 4U), "the editor runs on again");
  check(!g_endSplash && g_endRevealed,
        "the third frame ends the splash and the main window is revealed");
  check(ended_at(1000, 700),
        "a first launch opens the main window at the size it was created");
  check(entities_has_its_share(),
        "a first launch shares that window between the default panels");
}

void check_hub() noexcept {
  engine::EngineConfig config{};
  engine::configure_without_project(&config);
  config.core.platform.width = 900;
  config.core.platform.height = 650;
  check(forget_layout(), "no layout is stored before the hub");
  check(open_and_run(config, 2U), "the editor runs on the hub");
  check(stages_are(
            {LoadingStage::Audio, LoadingStage::Assets, LoadingStage::Scene}),
        "the hub names audio, assets and the scene, and no materials");
  check((g_count == 3U) && !g_splash[0] && !g_splash[2] && !g_revealed[2],
        "the hub shows no splash");
  check(!g_endSplash && g_endRevealed,
        "the hub's own first frames reveal its window");
  check(layout_stored(), "the hub's run stores its window");
}

/// A first project opened from the hub check_hub ran.
void check_project_after_hub() noexcept {
  engine::ProjectStorage storage{};
  engine::EngineConfig config{};
  check(open_sample(&storage, &config), "the sample project opens again");
  check(open_and_run(config, 4U), "the editor runs on it after the hub");
  check(ended_at(900, 650),
        "a project opened after the hub has the window the hub stored");
  check(entities_has_its_share(),
        "a project opened after the hub shares it between the panels");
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
  std::error_code error{};
  const fs::path folder =
      fs::temp_directory_path(error) / "engine_project_loading_screen_test";
  engine::tests::UserDataFolder user;
  if (error || !user.use_empty(folder)) {
    std::fprintf(stderr, "FAIL: no folder for the per-user data\n");
    return 3;
  }

  check_project();
  check_hub();
  check_project_after_hub();

  engine::runtime::set_editor_bridge(g_editor);
  fs::remove_all(folder, error);
  if (g_failures != 0) {
    std::fprintf(stderr, "project_loading_screen_test: %d failure(s)\n",
                 g_failures);
    return 1;
  }
  std::printf("project_loading_screen_test: passed\n");
  return 0;
}
