// Checks MCP's message framing (McpLines, mcp_lines_front, mcp_lines_pop),
// which the stdio and socket transports and the engine_mcp relay all read
// through: whole newline-delimited messages come out one at a time with
// their CR and LF removed, a partial line waits for more bytes, and a line
// longer than kMaxMcpMessageBytes is reported once and its bytes dropped as
// they arrive, whether its newline is already buffered or comes later.

#include "engine/core/mcp_server.h"

#include <cstdio>
#include <cstring>
#include <string_view>

namespace {

using namespace engine::core;

int g_failures = 0;

void expect(bool condition, const char *what) noexcept {
  if (!condition) {
    std::fprintf(stderr, "FAIL: %s\n", what);
    ++g_failures;
  }
}

/// Appends `count` copies of `c`, as a read would; false when it would not
/// fit, which a transport never asks for.
bool feed_repeated(McpLines &lines, char c, std::size_t count) noexcept {
  if (count > sizeof(lines.bytes) - lines.used) {
    return false;
  }
  std::memset(lines.bytes + lines.used, c, count);
  lines.used += count;
  return true;
}

bool feed(McpLines &lines, std::string_view text) noexcept {
  if (text.size() > sizeof(lines.bytes) - lines.used) {
    return false;
  }
  std::memcpy(lines.bytes + lines.used, text.data(), text.size());
  lines.used += text.size();
  return true;
}

/// True when the front is exactly the message `expected`; pops it.
bool next_is(McpLines &lines, std::string_view expected) noexcept {
  const char *text = nullptr;
  std::size_t length = 0U;
  if (mcp_lines_front(lines, &text, &length) != McpLine::Message) {
    return false;
  }
  const bool same = std::string_view(text, length) == expected;
  mcp_lines_pop(lines);
  return same;
}

McpLine front_kind(McpLines &lines) noexcept {
  const char *text = nullptr;
  std::size_t length = 0U;
  return mcp_lines_front(lines, &text, &length);
}

/// Not on the stack: an McpLines holds two messages' worth of bytes.
McpLines g_lines{};

void test_messages() noexcept {
  g_lines = McpLines{};
  expect(front_kind(g_lines) == McpLine::None, "an empty buffer has none");
  mcp_lines_pop(g_lines);
  expect(g_lines.used == 0U, "a pop after None removes nothing");

  expect(feed(g_lines, "{\"a\":1}\n{\"b\":2}\r\n\n{\"c\""), "fed");
  expect(next_is(g_lines, "{\"a\":1}"), "a message comes out without its LF");
  expect(next_is(g_lines, "{\"b\":2}"), "a CRLF line end is removed whole");
  expect(next_is(g_lines, ""), "an empty line is an empty message");
  expect(front_kind(g_lines) == McpLine::None,
         "a partial line waits for its newline");
  expect(g_lines.used == 4U, "and stays buffered");
  expect(feed(g_lines, ":3}\n"), "fed");
  expect(next_is(g_lines, "{\"c\":3}"), "it comes out once complete");
  expect(g_lines.used == 0U, "the buffer is empty after the last message");
}

void test_message_limit() noexcept {
  g_lines = McpLines{};
  expect(feed_repeated(g_lines, 'x', kMaxMcpMessageBytes) &&
             feed(g_lines, "\r\n"),
         "fed");
  const char *text = nullptr;
  std::size_t length = 0U;
  expect((mcp_lines_front(g_lines, &text, &length) == McpLine::Message) &&
             (length == kMaxMcpMessageBytes),
         "a message of exactly the limit, CR aside, is a message");
  mcp_lines_pop(g_lines);
  expect(g_lines.used == 0U, "and pops whole");

  expect(feed_repeated(g_lines, 'x', kMaxMcpMessageBytes + 1U) &&
             feed(g_lines, "\n{\"next\":1}\n"),
         "fed");
  expect(front_kind(g_lines) == McpLine::Oversized,
         "one byte over the limit, newline already read, is oversized");
  mcp_lines_pop(g_lines);
  expect(next_is(g_lines, "{\"next\":1}"),
         "and the message after it is unaffected");
}

void test_oversized_in_pieces() noexcept {
  g_lines = McpLines{};
  expect(feed_repeated(g_lines, 'x', kMaxMcpMessageBytes), "fed");
  expect(front_kind(g_lines) == McpLine::Oversized,
         "a line at the limit with no newline yet is already too long");
  mcp_lines_pop(g_lines);
  expect(g_lines.used == 0U, "what arrived of it is dropped");

  expect(feed_repeated(g_lines, 'x', kMaxMcpMessageBytes), "fed");
  expect(front_kind(g_lines) == McpLine::None,
         "more of the same line is dropped without a second report");
  expect(g_lines.used == 0U, "so the buffer never fills");

  expect(feed(g_lines, "tail\n{\"after\":1}\n"), "fed");
  expect(next_is(g_lines, "{\"after\":1}"),
         "its tail ends at its newline and the next message comes out");
  expect(front_kind(g_lines) == McpLine::None, "and nothing else is left");
}

} // namespace

/// Runs the framing checks; exit 1 on any failure.
int main() {
  test_messages();
  test_message_limit();
  test_oversized_in_pieces();
  if (g_failures != 0) {
    std::fprintf(stderr, "mcp_lines: %d failure(s)\n", g_failures);
    return 1;
  }
  std::printf("mcp_lines: all checks passed\n");
  return 0;
}
