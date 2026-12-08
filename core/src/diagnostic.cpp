// Builds diagnostic records: the level, channel and message a record
// starts with, and the path it is about. Delivering one is the log's
// (log_diagnostic in engine/core/logging.h).

#include "engine/core/diagnostic.h"
#include "engine/core/string_util.h"

#include <cstring>

namespace engine::core {

Diagnostic make_diagnostic(LogLevel level, const char *channel,
                           const char *message) noexcept {
  Diagnostic record{};
  record.level = level;
  copy_string(record.channel, sizeof(record.channel), channel);
  if (message == nullptr) {
    return record;
  }
  const std::size_t length = std::strlen(message);
  if (length < sizeof(record.message)) {
    std::memcpy(record.message, message, length + 1U);
  } else {
    constexpr char kCut[] = "...";
    const std::size_t keep = sizeof(record.message) - sizeof(kCut);
    std::memcpy(record.message, message, keep);
    std::memcpy(record.message + keep, kCut, sizeof(kCut));
  }
  return record;
}

Diagnostic make_diagnostic(LogLevel level, LogChannel channel,
                           const char *message) noexcept {
  return make_diagnostic(level, log_channel_name(channel), message);
}

void diagnostic_set_path(Diagnostic *diagnostic, const char *path) noexcept {
  if (diagnostic != nullptr) {
    copy_string(diagnostic->path, sizeof(diagnostic->path), path);
  }
}

} // namespace engine::core
