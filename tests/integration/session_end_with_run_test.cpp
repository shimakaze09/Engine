// Verifies that a run ends the play session it still has, however the run
// itself ends (#1683; #241 had it for the window's close button alone): an
// agent's quit, a frame limit, and the editor's File > Exit and Close
// Project, which their menus ask for in the middle of a frame.
// on_end_play runs once, is the last the session's scripts hear and can
// still change the World; after a quit asked for between two frames no
// further step runs; a session that Stop has ended is not ended again; and a
// recording holds the session's last step as its replay reaches it, not as
// the end hooks leave it.
//
// Drives the production pipeline, for the player without a bridge, on one
// worker thread and on several, and for the editor with one wired to the
// real editor session, whose render hook is where the author picks from the
// menus.

#include <cstdint>
#include <cstdio>
#include <cstring>
#include <fstream>
#include <initializer_list>
#include <string>
#include <utility>

#include "../asset_root.h"
#include "../script_host.h"
#include "../test_harness.h"
#include "editor_play_mode.h"
#include "editor_project_hub.h"
#include "editor_session.h"
#include "editor_shortcuts.h"
#include "engine/core/console.h"
#include "engine/core/logging.h"
#include "engine/editor/editor.h"
#include "engine/engine.h"
#include "engine/project.h"
#include "engine/runtime/editor_bridge.h"
#include "engine/runtime/engine_pipeline.h"
#include "engine/runtime/play_recording.h"
#include "engine_pipeline_test_hooks.h"

namespace {

namespace ed = engine::editor;
namespace rt = engine::runtime;

engine::tests::TestContext g_tests{};

constexpr const char *kScriptPath = "session_end_with_run_test.lua";
constexpr const char *kDemoPath = "session_end_with_run_test.demo";
constexpr const char *kInputPath = "session_end_with_run_test.input";

/// The entity is moved by its end hook, which reads the place back.
constexpr const char *kScript =
    "local M = {}\n"
    "function M.on_tick(self, dt)\n"
    "  engine.log('session ticked')\n"
    "end\n"
    "function M.on_end_play(self)\n"
    "  engine.set_position(self, 100.0, 0.0, 0.0)\n"
    "  local x = engine.get_position(self)\n"
    "  engine.log(string.format('session ended at %.1f', x))\n"
    "end\n"
    "return M\n";

/// What a run said, in order: t for a tick, e for the end hook that moved
/// its entity, ! for anything the engine logged as an error.
std::string g_heard;

void hear(engine::core::LogLevel level, const char * /*channel*/,
          const char *message, void * /*userData*/) noexcept {
  if (level == engine::core::LogLevel::Error) {
    g_heard += '!';
  }
  if (std::strstr(message, "session ticked") != nullptr) {
    g_heard += 't';
  }
  if (std::strstr(message, "session ended at 100.0") != nullptr) {
    g_heard += 'e';
  }
}

/// What the author picks while this frame's menus are drawn; null for
/// nothing.
void (*g_menu)() = nullptr;

void draw_menus(float /*frameMs*/, float /*utilizationPct*/) noexcept {
  if (g_menu != nullptr) {
    std::exchange(g_menu, nullptr)();
  }
}

/// The editor's own session behind the bridge, minus the UI.
rt::EditorBridge editor_without_ui() noexcept {
  rt::EditorBridge bridge{};
  bridge.render = &draw_menus;
  bridge.set_world = &ed::editor_set_world;
  bridge.is_playing = &ed::editor_is_playing;
  bridge.is_paused = &ed::editor_is_paused;
  bridge.consume_play_transition = &ed::consume_play_transition;
  bridge.complete_play_stop = &ed::finish_play_stop;
  return bridge;
}

const rt::EditorBridge kEditor = editor_without_ui();

/// The worker threads of the runs that follow; 0 leaves it to the engine.
std::uint32_t g_workers = 1U;

/// Runs a scripted entity's World through `bridge` (null for the player)
/// until the run ends by itself, calling `before` with each frame's number
/// ahead of it, and returns what it said.
std::string run(const rt::EditorBridge *bridge, std::uint32_t frameLimit,
                void (*before)(int frame)) {
  constexpr int kMostFrames = 20;
  rt::set_editor_bridge(bridge);
  g_heard.clear();
  engine::EngineConfig config{};
  config.core.platform.headless = true;
  config.core.workerThreads = g_workers;
  if (!engine::bootstrap(config)) {
    g_tests.fail("bootstrap");
    return {};
  }
  {
    engine::EnginePipeline pipeline;
    bool running = pipeline.initialize(frameLimit) &&
                   (engine::tests::attach_script_host(
                        *engine::EnginePipelineTestAccess::world(pipeline),
                        kScriptPath) != rt::kInvalidEntity) &&
                   pipeline.set_frame_delta_override(1.0 / 60.0) &&
                   engine::core::log_register_sink(&hear, nullptr);
    g_tests.check(running, "a run starts");
    ed::editor_session().initialized = (bridge != nullptr);
    for (int frame = 0; running && (frame < kMostFrames); ++frame) {
      if (before != nullptr) {
        before(frame);
      }
      running = pipeline.execute_frame();
    }
    g_tests.check(!running, "the run ends by itself");
    engine::core::log_unregister_sink(&hear, nullptr);
    pipeline.teardown();
  }
  engine::shutdown();
  ed::editor_session().initialized = false;
  ed::reset_editor_session_residue();
  return g_heard;
}

/// Whether `heard` is some ticks, one end hook, and nothing after it.
bool ended_once(const std::string &heard) {
  const std::size_t end = heard.find_first_not_of('t');
  return (end != std::string::npos) && (end > 0U) &&
         (heard.compare(end, std::string::npos, "e") == 0);
}

void ask_agent_to_quit() {
  engine::core::ConsoleResult result{};
  g_tests.check(engine::core::console_execute("quit", &result) && result.ok,
                "an agent asks the player to quit");
}

void check_player() {
  g_tests.check(ended_once(run(nullptr, 5U, nullptr)),
                "a frame limit ends the session with the run");

  static std::size_t saidBeforeQuit = 0U;
  const std::string quit = run(nullptr, 0U, [](int frame) {
    if (frame == 5) {
      saidBeforeQuit = g_heard.size();
      ask_agent_to_quit();
    }
  });
  g_tests.check(ended_once(quit) && (quit.size() == (saidBeforeQuit + 1U)),
                "an agent's quit ends it before another step");
}

void check_editor() {
  const std::string exited = run(&kEditor, 0U, [](int frame) {
    if (frame == 1) {
      ed::start_play_mode();
    } else if (frame == 5) {
      g_menu = []() {
        static_cast<void>(ed::run_editor_action(ed::EditorAction::Exit));
      };
    }
  });
  g_tests.check(ended_once(exited), "File > Exit ends the session");

  const std::string paused = run(&kEditor, 0U, [](int frame) {
    if (frame == 1) {
      ed::start_play_mode();
    } else if (frame == 4) {
      ed::pause_play_mode();
    } else if (frame == 6) {
      g_menu = []() {
        static_cast<void>(ed::run_editor_action(ed::EditorAction::Exit));
      };
    }
  });
  g_tests.check(ended_once(paused), "and a paused one");

  const std::string closed = run(&kEditor, 0U, [](int frame) {
    if (frame == 1) {
      ed::start_play_mode();
    } else if (frame == 5) {
      g_menu = &ed::project_hub_close_project;
    }
  });
  char path[8] = {};
  bool toHub = false;
  g_tests.check(engine::take_project_switch(path, sizeof(path), &toHub) &&
                    toHub,
                "Close Project goes to the hub");
  g_tests.check(ended_once(closed), "Close Project ends the session");

  const std::string stopped = run(&kEditor, 0U, [](int frame) {
    if (frame == 1) {
      ed::start_play_mode();
    } else if (frame == 4) {
      ed::stop_play_mode();
    } else if (frame == 6) {
      g_menu = []() {
        static_cast<void>(ed::run_editor_action(ed::EditorAction::Exit));
      };
    }
  });
  g_tests.check(ended_once(stopped), "one that Stop ended is not ended again");
}

/// The replay goes past the recording's last step, where its session is
/// still in play.
void check_recording() {
  static_cast<void>(run(nullptr, 5U, [](int frame) {
    if (frame == 0) {
      g_tests.check(rt::begin_play_recording(kDemoPath), "a recording begins");
    }
  }));
  static_cast<void>(run(nullptr, 9U, [](int frame) {
    if (frame == 0) {
      g_tests.check(rt::begin_play_replay(kDemoPath), "its replay begins");
    }
  }));
  const rt::PlayReplayReport report = rt::play_replay_report();
  g_tests.check(report.finished && (report.recorded > 1U) &&
                    (report.compared == report.recorded) &&
                    (report.mismatched == 0U),
                "a replay meets the last step of a run a frame limit ended");
}

} // namespace

int main() {
  if (!engine::tests::enter_asset_root()) {
    return 2;
  }
  std::ofstream(kScriptPath, std::ios::trunc) << kScript;
  static_cast<void>(std::remove(kDemoPath));
  static_cast<void>(std::remove(kInputPath));
  for (const std::uint32_t workers : {4U, 0U, 1U}) {
    g_workers = workers;
    check_player();
  }
  check_editor();
  check_recording();
  static_cast<void>(std::remove(kScriptPath));
  static_cast<void>(std::remove(kDemoPath));
  static_cast<void>(std::remove(kInputPath));
  return g_tests.finish("session_end_with_run");
}
