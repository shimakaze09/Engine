// The engine's process lifetime: bootstrap with a configuration, the main
// loop, shutdown, and the exit codes a run ends with. Includes
// engine_config.h, so a caller sees the configuration types too.

#pragma once

#include <cstddef>
#include <cstdint>

#include "engine/core/bootstrap.h"
#include "engine/engine_config.h"

namespace engine {

/// Outcome of engine::run for process exit-code mapping.
enum class RunResult : std::uint8_t {
  /// Graceful stop: quit request or the max-frame budget was reached.
  Stopped = 0,
  /// Runtime pipeline initialization failed before the first frame, or
  /// run() was called without a bootstrap.
  FatalInitialization,
  /// A frame stage terminated the loop fatally.
  FatalFrame,
};

/// Process exit codes: one per way a run can end, so a launcher or CI
/// step can tell a refused bootstrap from a fatal frame.
enum class ExitCode : int {
  Ok = 0,
  BootstrapFailed = 1,
  FatalInitialization = 2,
  FatalFrame = 3,
  /// The graphics device failed (lost, reset, or a fatal backend error);
  /// the process ends inside the renderer, after the recovery copy.
  FatalDevice = 4,
};

/// Bootstrap stages a test may fail on purpose; None injects nothing.
enum class BootstrapStage : std::uint8_t {
  None = 0,
  Core,
  Mount,
  RenderDevice,
  EditorBridge,
  Scripting,
  Audio,
  TextureSystem,
};

/// Boots the engine with the default configuration.
bool bootstrap() noexcept;
/// Boots the engine with explicit app/runtime configuration. A failure at
/// any stage closes the stages already opened, in reverse, and returns
/// the active configuration to its defaults; a second bootstrap while one
/// is running is refused.
bool bootstrap(const EngineConfig &config) noexcept;
/// True between a successful bootstrap and its shutdown.
bool is_bootstrapped() noexcept;
/// Test-only fault injection: the next bootstrap fails at `stage` through
/// that stage's production failure path; consumed once.
void inject_bootstrap_failure(BootstrapStage stage) noexcept;
/// Runs the main loop; reports whether it stopped gracefully or fatally.
RunResult run(std::uint32_t maxFrames = 0U) noexcept;
/// Maps a run result to its ExitCode value (0 only for Stopped).
int run_result_exit_code(RunResult result) noexcept;
/// After a run that ended fatally: the one-line note for the user saying
/// where the unsaved work was saved, or "" when nothing needed saving or
/// nothing could be. Kept until the next bootstrap, so it can be shown
/// after shutdown.
const char *fatal_recovery_note() noexcept;
/// Closes every stage bootstrap opened; idempotent.
void shutdown() noexcept;

} // namespace engine
