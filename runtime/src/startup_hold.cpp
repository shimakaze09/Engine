// Implements StartupHold (startup_hold.h).

#include "startup_hold.h"

#include <cstdio>

#include "engine/core/logging.h"

namespace engine::runtime {

bool StartupHold::end_frame(const StartupFrame &frame) noexcept {
  if (!m_holds) {
    return false;
  }
  ++m_frames;
  m_seconds += frame.seconds;
  const bool ready = !frame.loading && frame.drawsReady;
  if (!ready && (m_seconds < m_maxSeconds)) {
    return false;
  }
  m_holds = false;
  char message[192] = {};
  if (ready) {
    std::snprintf(message, sizeof(message),
                  "the first scene was ready after %.2f s, %u frames",
                  m_seconds, m_frames);
  } else {
    std::snprintf(message, sizeof(message),
                  "the first scene shows unfinished after %.1f s: %s, and %u "
                  "kinds of draw wait for their pipelines",
                  m_seconds,
                  frame.loading ? "part of it still loads" : "it has loaded",
                  frame.kindsWaiting);
  }
  core::log_message(ready ? core::LogLevel::Trace : core::LogLevel::Warning,
                    "engine", message);
  return true;
}

} // namespace engine::runtime
