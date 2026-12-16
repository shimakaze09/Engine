// Verifies a running engine is quiet: once its first frame has run, the
// frames of a steady scene log nothing at any level. Frame, entity and
// asset counts belong to the stats overlay and the profiler, never to the
// log, which holds what happened, as Unity's Console and Unreal's output
// log do. The run boots the empty startup scene headless at a fixed 60 Hz
// frame delta and plays 120 frames after the first.

#include "../asset_root.h"
#include "engine/core/logging.h"
#include "engine/engine.h"
#include "engine/runtime/engine_pipeline.h"

#include <cstdio>

namespace {

int g_failures = 0;
int g_lines = 0;
bool g_counting = false;

#define CHECK(cond, msg)                                                       \
  do {                                                                         \
    if (!(cond)) {                                                             \
      std::fprintf(stderr, "FAIL: %s (line %d)\n", (msg), __LINE__);           \
      ++g_failures;                                                            \
    }                                                                          \
  } while (false)

/// Counts every line logged while counting is on, and names it.
void count_lines(engine::core::LogLevel, const char *channel,
                 const char *message, void *) noexcept {
  if (g_counting) {
    ++g_lines;
    std::fprintf(stderr, "logged in a steady frame: [%s] %s\n",
                 (channel != nullptr) ? channel : "",
                 (message != nullptr) ? message : "");
  }
}

} // namespace

/// Runs this executable or test program.
int main() {
  if (!engine::tests::enter_asset_root()) {
    std::fprintf(stderr, "FAIL: could not locate bundled assets\n");
    return 1;
  }

  engine::EngineConfig config{};
  config.core.platform.headless = true;
  if (!engine::bootstrap(config)) {
    std::fprintf(stderr, "FAIL: bootstrap\n");
    return 2;
  }
  const bool sinkOk = engine::core::log_register_sink(&count_lines, nullptr);
  CHECK(sinkOk, "register the log sink");

  {
    engine::EnginePipeline pipeline;
    const engine::MeshReadiness before = pipeline.mesh_readiness();
    CHECK((before.meshComponents == 0U) && (before.ready == 0U),
          "a pipeline with no run counts no meshes");
    if (!pipeline.initialize(0U)) {
      std::fprintf(stderr, "FAIL: pipeline initialize\n");
      pipeline.teardown();
      engine::shutdown();
      return 3;
    }
    CHECK(pipeline.set_frame_delta_override(1.0 / 60.0),
          "fix the frame delta");
    CHECK(pipeline.execute_frame(), "the first frame");
    g_counting = true;
    for (int frame = 1; frame <= 120; ++frame) {
      CHECK(pipeline.execute_frame(), "frame");
    }
    g_counting = false;
    pipeline.teardown();
  }

  if (sinkOk) {
    engine::core::log_unregister_sink(&count_lines, nullptr);
  }
  engine::shutdown();

  if (g_lines != 0) {
    std::fprintf(stderr, "FAIL: %d lines logged in 120 steady frames\n",
                 g_lines);
    ++g_failures;
  }
  if (g_failures != 0) {
    std::fprintf(stderr, "quiet_frames_test: %d failure(s)\n", g_failures);
    return 1;
  }
  std::printf("quiet_frames_test: all checks passed\n");
  return 0;
}
