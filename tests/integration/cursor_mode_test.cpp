// A Lua game captures the cursor for mouse look (#896): engine.set_cursor_mode
// takes it through the production pipeline, a focus loss gives it back
// and focus returning takes it again, and the session's end frees it, so a
// game never leaves the author's cursor held. Under an editor the game
// holds the cursor only while its Game view has focus, and Stop frees it.
//
// Drives the production pump with native focus events pushed into the
// queue; headless the platform records the mode it would apply.

#include "../asset_root.h"
#include "../script_host.h"
#include "engine/core/game_cursor.h"
#include "engine/core/platform.h"
#include "engine/engine.h"
#include "engine/runtime/editor_bridge.h"
#include "engine/runtime/engine_pipeline.h"
#include "engine/scripting/bindable_api.h"
#include "engine_pipeline_test_hooks.h"

#include <SDL3/SDL.h>

#include <cstdio>
#include <cstring>
#include <fstream>

namespace {

using engine::core::CursorMode;

constexpr const char *kScriptPath = "cursor_mode_test.lua";

int g_failures = 0;

#define CHECK(cond, msg)                                                       \
  do {                                                                         \
    if (!(cond)) {                                                             \
      std::fprintf(stderr, "FAIL: %s (line %d)\n", (msg), __LINE__);           \
      ++g_failures;                                                            \
    }                                                                          \
  } while (false)

/// Captures the cursor as play begins and publishes what the game reads
/// back, and whether an unknown mode was refused.
bool write_script() noexcept {
  std::ofstream out(kScriptPath, std::ios::trunc);
  out << "local M = {}\n"
         "function M.on_begin_play(self)\n"
         "  local refused = not engine.set_cursor_mode('locked')\n"
         "  local taken = engine.set_cursor_mode('captured')\n"
         "  engine.set_game_state(string.format('%s %s %s',\n"
         "    tostring(refused), tostring(taken), engine.cursor_mode()))\n"
         "end\n"
         "return M\n";
  return static_cast<bool>(out);
}

bool push_focus(bool gained) noexcept {
  SDL_Event event{};
  event.type =
      gained ? SDL_EVENT_WINDOW_FOCUS_GAINED : SDL_EVENT_WINDOW_FOCUS_LOST;
  return SDL_PushEvent(&event);
}

/// Runs two frames: the events land in the first, and the second shows the
/// mode settled.
bool run_frames(engine::EnginePipeline &pipeline) noexcept {
  return pipeline.execute_frame() && pipeline.execute_frame();
}

void check_session() noexcept {
  using engine::core::platform_cursor_mode;
  engine::EnginePipeline pipeline;
  if (!pipeline.initialize(0U) ||
      (engine::tests::attach_script_host(
           *engine::EnginePipelineTestAccess::world(pipeline), kScriptPath) ==
       engine::runtime::kInvalidEntity)) {
    pipeline.teardown();
    CHECK(false, "pipeline initialize");
    return;
  }
  CHECK(pipeline.set_frame_delta_override(1.0 / 60.0), "delta override");
  CHECK(run_frames(pipeline), "frames as play begins");
  const char *state = engine::scripting::bindable_get_game_state();
  CHECK((state != nullptr) && (std::strcmp(state, "true true captured") == 0),
        "the script's request is taken and an unknown mode refused");
  CHECK(platform_cursor_mode() == CursorMode::Captured,
        "the game holds the cursor while its window has focus");

  CHECK(push_focus(false) && run_frames(pipeline), "frames after focus loss");
  CHECK(platform_cursor_mode() == CursorMode::Visible,
        "a focus loss frees the cursor");
  CHECK(engine::core::game_cursor_mode() == CursorMode::Captured,
        "the game's request outlasts the focus loss");
  CHECK(push_focus(true) && run_frames(pipeline), "frames after focus return");
  CHECK(platform_cursor_mode() == CursorMode::Captured,
        "focus returning captures the cursor again");

  pipeline.teardown();
  CHECK(platform_cursor_mode() == CursorMode::Visible,
        "the session's end frees the cursor");
  CHECK(engine::core::game_cursor_mode() == CursorMode::Visible,
        "and forgets the request");
}

bool g_playing = false;
bool g_gameViewFocused = false;
bool bridge_is_playing() noexcept { return g_playing; }
bool bridge_is_paused() noexcept { return false; }
bool bridge_game_has_focus() noexcept { return g_playing && g_gameViewFocused; }

/// The same game under an editor bridge whose Game view gains and loses
/// focus, then whose Stop ends the session.
void check_editor_session() noexcept {
  using engine::core::platform_cursor_mode;
  engine::runtime::EditorBridge bridge{};
  bridge.is_playing = &bridge_is_playing;
  bridge.is_paused = &bridge_is_paused;
  bridge.game_has_focus = &bridge_game_has_focus;
  engine::runtime::set_editor_bridge(&bridge);
  g_playing = true;
  g_gameViewFocused = true;
  engine::EnginePipeline pipeline;
  if (!pipeline.initialize(0U) ||
      (engine::tests::attach_script_host(
           *engine::EnginePipelineTestAccess::world(pipeline), kScriptPath) ==
       engine::runtime::kInvalidEntity)) {
    pipeline.teardown();
    engine::runtime::set_editor_bridge(nullptr);
    CHECK(false, "pipeline initialize under an editor");
    return;
  }
  CHECK(pipeline.set_frame_delta_override(1.0 / 60.0), "delta override");
  CHECK(run_frames(pipeline), "frames as play begins in the editor");
  CHECK(platform_cursor_mode() == CursorMode::Captured,
        "a focused Game view holds the game's cursor");
  g_gameViewFocused = false;
  CHECK(run_frames(pipeline), "frames with the Game view unfocused");
  CHECK(platform_cursor_mode() == CursorMode::Visible,
        "an unfocused Game view frees the cursor");
  g_gameViewFocused = true;
  CHECK(run_frames(pipeline), "frames with the Game view focused again");
  CHECK(platform_cursor_mode() == CursorMode::Captured,
        "focusing the Game view captures it again");
  g_playing = false;
  CHECK(run_frames(pipeline), "frames after Stop");
  CHECK(platform_cursor_mode() == CursorMode::Visible, "Stop frees the cursor");
  CHECK(engine::core::game_cursor_mode() == CursorMode::Visible,
        "and forgets the session's request");
  pipeline.teardown();
  engine::runtime::set_editor_bridge(nullptr);
}

} // namespace

/// Runs this executable or test program.
int main() {
  if (!engine::tests::enter_asset_root()) {
    std::fprintf(stderr, "FAIL: could not locate bundled assets\n");
    return 1;
  }
  if (!write_script()) {
    std::fprintf(stderr, "FAIL: write the test script\n");
    return 1;
  }
  engine::EngineConfig config{};
  config.core.platform.headless = true;
  config.core.workerThreads = 1U;
  if (!engine::bootstrap(config)) {
    std::fprintf(stderr, "FAIL: bootstrap\n");
    std::remove(kScriptPath);
    return 2;
  }
  check_session();
  check_editor_session();
  engine::shutdown();
  std::remove(kScriptPath);

  if (g_failures != 0) {
    std::fprintf(stderr, "cursor_mode_test: %d failure(s)\n", g_failures);
    return 1;
  }
  std::printf("cursor_mode_test: all checks passed\n");
  return 0;
}
