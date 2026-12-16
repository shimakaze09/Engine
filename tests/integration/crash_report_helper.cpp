// Helper for crash_report_test.cmake: bootstraps the engine, runs frames
// so the frame index and the stage table are live, then faults on purpose
// inside a known stage. The parent reads stderr and checks the report
// names the build, the frame, the stage and the thread.
//
// The fault has to happen while a stage is running, not between frames --
// reporting "between-frames" would not distinguish a working stage
// publication from no publication at all. The editor bridge is the seam:
// the render stage calls the bridge's render hook every frame, so a hook
// that faults faults inside stage_render. The report must then name that
// stage and a non-zero frame.
//
// argv[1] selects what to do, so one binary covers every case the driver
// needs:
//   report   write a report directly, without faulting
//   segv     fault inside the render stage

#include "engine/core/crash_report.h"
#include "engine/core/logging.h"
#include "engine/engine.h"
#include "engine/runtime/editor_bridge.h"
#include "engine/runtime/engine_pipeline.h"

#include <cstdio>
#include <cstring>

namespace {

bool g_armed = false;

/// Raises the fault from inside a stage. Reached through the bridge's
/// render hook, which the render stage calls.
void fault_now() noexcept {
  // Volatile so the store is not optimised away, and through a null
  // pointer so this is a genuine SIGSEGV rather than a raise() that could
  // pass while real faults did not.
  volatile int *target = nullptr;
  *target = 1;
}

/// Faults once a frame has been counted, so both facts the report prints
/// are non-trivial.
void arming_render(float /*frameMs*/, float /*utilizationPct*/) noexcept {
  if (g_armed && (engine::core::log_current_frame_index() >= 1U)) {
    g_armed = false;
    fault_now();
  }
}

/// A bridge holding only the faulting render hook.
const engine::runtime::EditorBridge kArmingBridge = [] {
  engine::runtime::EditorBridge bridge{};
  bridge.render = &arming_render;
  return bridge;
}();

} // namespace

/// Runs this executable or test program.
int main(int argc, char **argv) {
  const char *mode = (argc > 1) ? argv[1] : "report";

  engine::EngineConfig config{};
  config.core.platform.headless = true;
  config.core.workerThreads = 1U;
  if (!engine::bootstrap(config)) {
    std::printf("HELPER-FAILED bootstrap\n");
    std::fflush(stdout);
    return 1;
  }

  if (std::strcmp(mode, "report") == 0) {
    // No fault: proves the report's content independently of whether a
    // signal handler was reached, so a failure in the driver's other case
    // can be told apart from a failure to format.
    engine::core::write_crash_report(2, "requested");
    engine::shutdown();
    return 0;
  }

  engine::runtime::set_editor_bridge(&kArmingBridge);
  engine::EnginePipeline pipeline;
  if (!pipeline.initialize(0U)) {
    std::printf("HELPER-FAILED pipeline\n");
    std::fflush(stdout);
    engine::shutdown();
    return 1;
  }
  static_cast<void>(pipeline.set_frame_delta_override(1.0 / 60.0));

  // Everything buffered so far is flushed before the fault, so the parent
  // can tell a helper that never got here from one whose report is
  // missing.
  std::printf("HELPER-READY\n");
  std::fflush(stdout);

  // The fault comes in frame 1's render stage, long before the bound.
  g_armed = true;
  for (int i = 0; i < 240; ++i) {
    static_cast<void>(pipeline.execute_frame());
  }

  // Only reached if the render hook never fired.
  std::printf("HELPER-FAILED no fault\n");
  std::fflush(stdout);
  pipeline.teardown();
  engine::shutdown();
  return 1;
}
