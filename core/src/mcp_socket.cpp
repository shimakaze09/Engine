// Serves MCP over a loopback TCP socket while the engine runs, so an
// agent's relay can reach an editor or player that is already open
// (decision 0027). One client at a time: a second waits in the listen
// queue until the first leaves. Messages use the stdio transport's
// framing (mcp_lines.h), one answered per frame, and a client that leaves
// ends only its connection, never the run.

#include "engine/core/mcp_server.h"

#include "engine/core/logging.h"
#include "engine/core/loopback_socket.h"
#include "mcp_lines.h"

#include <cstdio>

namespace engine::core {

namespace {

/// How long one response write may wait for a slow client to drain its
/// side before the connection is dropped: long enough for any client that
/// is reading, short enough that a stuck one cannot stall frames for long.
constexpr std::uint32_t kWriteWaitMs = 2000U;

SocketHandle g_listener = kNoSocket;
SocketHandle g_client = kNoSocket;
std::uint16_t g_port = 0U;
McpLines g_input{};

bool send_line(const char *text, std::size_t length, void *) noexcept {
  return loopback_write(g_client, text, length, kWriteWaitMs) &&
         loopback_write(g_client, "\n", 1U, kWriteWaitMs);
}

void drop_client(const char *why) noexcept {
  loopback_close(g_client);
  g_client = kNoSocket;
  g_input.used = 0U;
  g_input.discarding = false;
  log_message(LogLevel::Info, "mcp", why);
}

/// Reads what the client has sent into the buffer; false once it left.
bool read_available() noexcept {
  while (g_input.used < sizeof(g_input.bytes)) {
    std::size_t got = 0U;
    const SocketRead read = loopback_read(
        g_client, g_input.bytes + g_input.used,
        sizeof(g_input.bytes) - g_input.used, &got);
    if (read == SocketRead::Closed) {
      return false;
    }
    if (read == SocketRead::Empty) {
      return true;
    }
    g_input.used += got;
  }
  return true;
}

} // namespace

bool mcp_socket_start(std::uint16_t port) noexcept {
  if (g_listener != kNoSocket) {
    return false;
  }
  g_listener = loopback_listen(port, &g_port);
  if (g_listener == kNoSocket) {
    g_port = 0U;
    return false;
  }
  char text[96] = {};
  std::snprintf(text, sizeof(text), "serving MCP on 127.0.0.1:%u",
                static_cast<unsigned>(g_port));
  log_message(LogLevel::Info, "mcp", text);
  return true;
}

std::uint16_t mcp_socket_port() noexcept { return g_port; }

void mcp_socket_pump() noexcept {
  if (g_listener == kNoSocket) {
    return;
  }
  if (g_client == kNoSocket) {
    g_client = loopback_accept(g_listener);
    if (g_client == kNoSocket) {
      return;
    }
    log_message(LogLevel::Info, "mcp", "an MCP client connected");
  }
  const bool open = read_available();
  if (mcp_held()) {
    return; // the last call's work is still running
  }
  if (mcp_lines_answer_one(g_input, &send_line, nullptr)) {
    return;
  }
  if (!open) {
    mcp_lines_answer_rest(g_input, &send_line, nullptr);
    drop_client("the MCP client left");
  }
}

void mcp_socket_stop() noexcept {
  loopback_close(g_client);
  loopback_close(g_listener);
  g_client = kNoSocket;
  g_listener = kNoSocket;
  g_port = 0U;
  g_input.used = 0U;
  g_input.discarding = false;
}

void mcp_pump() noexcept {
  mcp_stdio_pump();
  mcp_socket_pump();
}

} // namespace engine::core
