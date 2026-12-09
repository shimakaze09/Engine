// Implements MCP's shared framing and the call hold.

#include "mcp_lines.h"

#include "engine/core/json.h"

#include <cstring>

namespace engine::core {

namespace {

McpHoldFn g_hold = nullptr;
void *g_holdUser = nullptr;

/// Answers `message` and sends the reply, if it has one.
void answer(const char *message, std::size_t length, McpSendFn send,
            void *user) noexcept {
  static JsonWriter writer;
  if (mcp_handle_message(message, length, writer) == McpReply::None) {
    return;
  }
  if (writer.ok()) {
    static_cast<void>(send(writer.result(), writer.result_size(), user));
    return;
  }
  constexpr const char kInternal[] =
      "{\"jsonrpc\":\"2.0\",\"id\":null,\"error\":{\"code\":-32603,"
      "\"message\":\"The response did not fit\"}}";
  static_cast<void>(send(kInternal, sizeof(kInternal) - 1U, user));
}

/// Removes the first `count` bytes from the buffer.
void consume(McpLines &lines, std::size_t count) noexcept {
  std::memmove(lines.bytes, lines.bytes + count, lines.used - count);
  lines.used -= count;
}

} // namespace

bool mcp_lines_answer_one(McpLines &lines, McpSendFn send,
                          void *user) noexcept {
  const char *newline =
      static_cast<const char *>(std::memchr(lines.bytes, '\n', lines.used));
  if (newline == nullptr) {
    if (lines.used >= kMaxMcpMessageBytes) {
      if (!lines.discarding) {
        answer("", 0U, send, user); // a parse error with a null id
      }
      lines.discarding = true;
      lines.used = 0U;
      return true;
    }
    return false;
  }
  const auto length = static_cast<std::size_t>(newline - lines.bytes);
  std::size_t body = length;
  if ((body > 0U) && (lines.bytes[body - 1U] == '\r')) {
    --body; // a CRLF line end
  }
  if (lines.discarding) {
    lines.discarding = false;
  } else if (body > kMaxMcpMessageBytes) {
    answer("", 0U, send, user);
  } else if (body > 0U) {
    answer(lines.bytes, body, send, user);
  }
  consume(lines, length + 1U);
  return true;
}

void mcp_lines_answer_rest(McpLines &lines, McpSendFn send,
                           void *user) noexcept {
  if ((lines.used > 0U) && !lines.discarding) {
    answer(lines.bytes, lines.used, send, user);
  }
  lines.used = 0U;
  lines.discarding = false;
}

void mcp_set_hold(McpHoldFn fn, void *user) noexcept {
  g_hold = fn;
  g_holdUser = user;
}

bool mcp_held() noexcept {
  return (g_hold != nullptr) && g_hold(g_holdUser);
}

} // namespace engine::core
