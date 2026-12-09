// Serves MCP over standard input and output: assembles newline-delimited
// messages from non-blocking reads, answers one per frame through
// mcp_handle_message, writes each response as one line, and asks the run
// loop to stop once the harness closes its end.

#include "engine/core/mcp_server.h"

#include "engine/core/json.h"
#include "engine/core/logging.h"
#include "engine/core/platform.h"

#include <cstdio>
#include <cstring>

namespace engine::core {

namespace {

/// Bytes read but not yet answered: whole lines, then a partial one.
struct InputBuffer final {
  char bytes[kMaxMcpMessageBytes * 2U] = {};
  std::size_t used = 0U;
  /// Dropping the rest of a line longer than kMaxMcpMessageBytes.
  bool discarding = false;
};

bool g_active = false;
bool g_closed = false;
bool g_quitRequested = false;
/// Where log lines went before serving, restored at stop: a host that
/// already sent them to stderr keeps stdout clear through its shutdown.
LogConsoleStream g_previousStream = LogConsoleStream::Stdout;
InputBuffer g_input{};
McpHoldFn g_hold = nullptr;
void *g_holdUser = nullptr;

/// The stream responses go to: stdout as it was before
/// mcp_stdio_claim_stdout set it aside, or stdout itself.
std::FILE *g_protocol = nullptr;

std::FILE *protocol_stream() noexcept {
  return (g_protocol != nullptr) ? g_protocol : stdout;
}

/// Writes `text` and a newline to the protocol stream and flushes, so the
/// harness reads the response at once.
void send_line(const char *text, std::size_t length) noexcept {
  std::FILE *out = protocol_stream();
  static_cast<void>(std::fwrite(text, 1U, length, out));
  static_cast<void>(std::fputc('\n', out));
  static_cast<void>(std::fflush(out));
}

/// Answers `message` and sends the reply, if it has one.
void answer(const char *message, std::size_t length) noexcept {
  static JsonWriter writer;
  if (mcp_handle_message(message, length, writer) == McpReply::None) {
    return;
  }
  if (writer.ok()) {
    send_line(writer.result(), writer.result_size());
    return;
  }
  constexpr const char kInternal[] =
      "{\"jsonrpc\":\"2.0\",\"id\":null,\"error\":{\"code\":-32603,"
      "\"message\":\"The response did not fit\"}}";
  send_line(kInternal, sizeof(kInternal) - 1U);
}

/// Reads what standard input holds into the buffer, without waiting.
void read_available() noexcept {
  while (!g_closed && (g_input.used < sizeof(g_input.bytes))) {
    std::size_t got = 0U;
    const StdinRead read = platform_read_stdin(
        g_input.bytes + g_input.used, sizeof(g_input.bytes) - g_input.used,
        &got);
    if (read == StdinRead::Closed) {
      g_closed = true;
    } else if (read == StdinRead::Empty) {
      return;
    }
    g_input.used += got;
  }
}

/// Removes the first `count` bytes from the buffer.
void consume(std::size_t count) noexcept {
  std::memmove(g_input.bytes, g_input.bytes + count, g_input.used - count);
  g_input.used -= count;
}

/// Answers the first complete line in the buffer, if any; true when one
/// was answered or dropped. An over-long line is answered with a parse
/// error once, and the rest of it is dropped as it arrives.
bool answer_one_line() noexcept {
  const char *newline =
      static_cast<const char *>(std::memchr(g_input.bytes, '\n', g_input.used));
  if (newline == nullptr) {
    if (g_input.used >= kMaxMcpMessageBytes) {
      if (!g_input.discarding) {
        answer("", 0U); // a parse error with a null id
      }
      g_input.discarding = true;
      g_input.used = 0U;
      return true;
    }
    return false;
  }
  const auto length = static_cast<std::size_t>(newline - g_input.bytes);
  std::size_t body = length;
  if ((body > 0U) && (g_input.bytes[body - 1U] == '\r')) {
    --body; // a CRLF line end
  }
  if (g_input.discarding) {
    g_input.discarding = false;
  } else if (body > kMaxMcpMessageBytes) {
    answer("", 0U);
  } else if (body > 0U) {
    answer(g_input.bytes, body);
  }
  consume(length + 1U);
  return true;
}

} // namespace

bool mcp_stdio_claim_stdout() noexcept {
  if (g_protocol == nullptr) {
    g_protocol = platform_claim_stdout();
  }
  return g_protocol != nullptr;
}

bool mcp_stdio_start() noexcept {
  if (g_active) {
    return false;
  }
  g_input = InputBuffer{};
  g_closed = false;
  g_quitRequested = false;
  g_active = true;
  g_previousStream = log_console_stream();
  log_set_console_stream(LogConsoleStream::Stderr);
  log_message(LogLevel::Info, "mcp",
              "serving MCP on standard input and output; log lines go to "
              "standard error");
  return true;
}

bool mcp_stdio_active() noexcept { return g_active; }

void mcp_set_hold(McpHoldFn fn, void *user) noexcept {
  g_hold = fn;
  g_holdUser = user;
}

void mcp_stdio_pump() noexcept {
  if (!g_active) {
    return;
  }
  read_available();
  if ((g_hold != nullptr) && g_hold(g_holdUser)) {
    return; // the last call's work is still running
  }
  if (answer_one_line()) {
    return;
  }
  if (g_closed && !g_quitRequested) {
    // A final message with no newline is still a message.
    if ((g_input.used > 0U) && !g_input.discarding) {
      answer(g_input.bytes, g_input.used);
    }
    g_input.used = 0U;
    g_quitRequested = true;
    log_message(LogLevel::Info, "mcp",
                "standard input closed; the run stops");
    request_platform_quit();
  }
}

void mcp_stdio_stop() noexcept {
  if (!g_active) {
    return;
  }
  g_active = false;
  log_set_console_stream(g_previousStream);
}

} // namespace engine::core
