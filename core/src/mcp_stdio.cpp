// Serves MCP over standard input and output: reads newline-delimited
// messages without blocking, answers one per frame through the shared
// framing (mcp_lines.h), writes each response as one line, and asks the
// run loop to stop once the harness closes its end.

#include "engine/core/mcp_server.h"

#include "engine/core/logging.h"
#include "mcp_lines.h"
#include "engine/core/platform.h"

#include <cstdio>
#include <cstring>

namespace engine::core {

namespace {

bool g_active = false;
bool g_closed = false;
bool g_quitRequested = false;
/// Where log lines went before serving, restored at stop: a host that
/// already sent them to stderr keeps stdout clear through its shutdown.
LogConsoleStream g_previousStream = LogConsoleStream::Stdout;
McpLines g_input{};

/// The stream responses go to: stdout as it was before
/// mcp_stdio_claim_stdout set it aside, or stdout itself.
std::FILE *g_protocol = nullptr;

std::FILE *protocol_stream() noexcept {
  return (g_protocol != nullptr) ? g_protocol : stdout;
}

/// Writes one response line to the protocol stream and flushes, so the
/// harness reads it at once.
bool send_line(const char *text, std::size_t length, void *) noexcept {
  std::FILE *out = protocol_stream();
  const bool wrote = (std::fwrite(text, 1U, length, out) == length) &&
                     (std::fputc('\n', out) != EOF);
  return (std::fflush(out) == 0) && wrote;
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
  g_input.used = 0U;
  g_input.discarding = false;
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

void mcp_stdio_pump() noexcept {
  if (!g_active) {
    return;
  }
  read_available();
  if (mcp_held()) {
    return; // the last call's work is still running
  }
  if (mcp_lines_answer_one(g_input, &send_line, nullptr)) {
    return;
  }
  if (g_closed && !g_quitRequested) {
    // A final message with no newline is still a message.
    mcp_lines_answer_rest(g_input, &send_line, nullptr);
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
