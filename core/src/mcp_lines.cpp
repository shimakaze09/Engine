// Implements MCP's message framing, answering a framed message, and the
// call hold.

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

McpLine mcp_lines_front(McpLines &lines, const char **text,
                        std::size_t *length) noexcept {
  lines.front = 0U;
  for (;;) {
    const char *newline =
        static_cast<const char *>(std::memchr(lines.bytes, '\n', lines.used));
    if (newline == nullptr) {
      if (lines.used < kMaxMcpMessageBytes) {
        return McpLine::None;
      }
      // The line is already too long; what has arrived of it goes now and
      // the rest as it arrives, until its newline.
      const bool first = !lines.discarding;
      lines.discarding = true;
      lines.used = 0U;
      return first ? McpLine::Oversized : McpLine::None;
    }
    const auto end = static_cast<std::size_t>(newline - lines.bytes);
    if (lines.discarding) {
      lines.discarding = false;
      consume(lines, end + 1U);
      continue;
    }
    std::size_t body = end;
    if ((body > 0U) && (lines.bytes[body - 1U] == '\r')) {
      --body; // a CRLF line end
    }
    lines.front = end + 1U;
    if (body > kMaxMcpMessageBytes) {
      return McpLine::Oversized;
    }
    *text = lines.bytes;
    *length = body;
    return McpLine::Message;
  }
}

void mcp_lines_pop(McpLines &lines) noexcept {
  consume(lines, lines.front);
  lines.front = 0U;
}

bool mcp_lines_answer_one(McpLines &lines, McpSendFn send,
                          void *user) noexcept {
  const char *text = nullptr;
  std::size_t length = 0U;
  switch (mcp_lines_front(lines, &text, &length)) {
  case McpLine::None:
    return false;
  case McpLine::Oversized:
    answer("", 0U, send, user); // a parse error with a null id
    break;
  case McpLine::Message:
    if (length > 0U) {
      answer(text, length, send, user);
    }
    break;
  }
  mcp_lines_pop(lines);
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
