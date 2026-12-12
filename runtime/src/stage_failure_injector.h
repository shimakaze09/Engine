// Declares the frame pipeline's fault-injection seam: the dbg_fail_frame_stage
// cvar names a graph stage that then reports a fatal failure through its
// production return path, once per set (the cvar clears itself), so tests
// drive the pipeline's real failure handling.

#pragma once

#include <cstdint>

#include "engine/core/cvar.h"

namespace engine::runtime {

/// Watches dbg_fail_frame_stage for the stage it names.
class StageFailureInjector final {
public:
  /// True once, logging an Error, when the cvar names `stageName`; the
  /// cvar is cleared so the next call is false. Every graph stage asks
  /// every frame, so the cvar's string is re-read only when its change
  /// stamp moves. Main thread.
  bool consume(const char *stageName) noexcept;

private:
  core::CVarRef m_cvar{"dbg_fail_frame_stage"};
  std::uint64_t m_stamp = 0U;
  char m_stage[64] = {};
};

} // namespace engine::runtime
