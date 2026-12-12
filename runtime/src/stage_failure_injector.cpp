// Implements the fault-injection seam declared in stage_failure_injector.h.

#include "stage_failure_injector.h"

#include <cstring>

#include "engine/core/logging.h"
#include "engine/core/string_util.h"

namespace engine::runtime {

bool StageFailureInjector::consume(const char *stageName) noexcept {
  const std::uint64_t stamp = m_cvar.change_stamp();
  if (stamp != m_stamp) {
    core::copy_string(m_stage, sizeof(m_stage), m_cvar.get_string(""));
    m_stamp = stamp;
  }
  if ((m_stage[0] == '\0') || (std::strcmp(m_stage, stageName) != 0)) {
    return false;
  }
  // The clear moves the stamp, so the next call re-reads the empty value.
  static_cast<void>(core::cvar_set_string("dbg_fail_frame_stage", ""));
  core::log_message(core::LogLevel::Error, "engine",
                    "injected frame-stage failure (dbg_fail_frame_stage)");
  return true;
}

} // namespace engine::runtime
