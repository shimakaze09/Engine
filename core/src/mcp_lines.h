// The framing MCP's transports share: newline-delimited JSON-RPC messages
// gathered from non-blocking reads, answered one at a time through
// mcp_handle_message, and the hold that keeps the next message waiting
// while the last call's work runs (mcp_set_hold).

#pragma once

#include "engine/core/mcp_server.h"

#include <cstddef>

namespace engine::core {

/// Bytes read but not yet answered: whole lines, then a partial one.
struct McpLines final {
  char bytes[kMaxMcpMessageBytes * 2U] = {};
  std::size_t used = 0U;
  /// Dropping the rest of a line longer than kMaxMcpMessageBytes.
  bool discarding = false;
};

/// Writes one response line, newline included; false when it could not.
using McpSendFn = bool (*)(const char *line, std::size_t length,
                           void *user) noexcept;

/// Answers the first complete line in `lines`, if any, through `send`;
/// true when one was answered or dropped. An over-long line is answered
/// with a parse error once, and the rest of it is dropped as it arrives.
bool mcp_lines_answer_one(McpLines &lines, McpSendFn send,
                          void *user) noexcept;

/// Answers what is left in `lines` as one final message, for a peer that
/// closed without a last newline, and empties it.
void mcp_lines_answer_rest(McpLines &lines, McpSendFn send,
                           void *user) noexcept;

/// Whether the hold mcp_set_hold installed keeps the next message waiting.
bool mcp_held() noexcept;

} // namespace engine::core
