// Serves MCP over a loopback TCP socket while the engine runs, so an
// agent's relay can reach an editor or player that is already open
// (decision 0027). One client at a time: a second waits in the listen
// queue until the first leaves. Messages use the stdio transport's
// framing (mcp_lines.h), one answered per frame, and a client that leaves
// ends only its connection, never the run.

#include "engine/core/mcp_server.h"

#include "engine/core/atomic_file.h"
#include "engine/core/command_line.h"
#include "engine/core/logging.h"
#include "engine/core/loopback_socket.h"
#include "engine/core/platform.h"
#include "mcp_lines.h"

#include <cstdio>
#include <cstring>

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

/// Names the bound port in the port file, so a relay finds this engine;
/// a failure is said and leaves serving as it was.
void write_port_file() noexcept {
  char saveDir[512] = {};
  char path[600] = {};
  char text[16] = {};
  const int length = std::snprintf(text, sizeof(text), "%u\n",
                                   static_cast<unsigned>(g_port));
  // A fresh profile has no per-user directory until something makes it.
  if (!platform_get_save_dir(saveDir, sizeof(saveDir)) ||
      !create_directories_durably(saveDir) ||
      !mcp_port_file_path(path, sizeof(path)) || (length <= 0) ||
      !atomic_write_file(path, text, static_cast<std::size_t>(length))) {
    log_message(LogLevel::Warning, "mcp",
                "could not name the MCP port in the per-user port file; a "
                "relay has to be told the port");
  }
}

} // namespace

bool mcp_port_file_path(char *out, std::size_t capacity) noexcept {
  char saveDir[512] = {};
  if ((out == nullptr) || !platform_get_save_dir(saveDir, sizeof(saveDir))) {
    return false;
  }
  const std::size_t length = std::strlen(saveDir);
  const bool separator = (length > 0U) && ((saveDir[length - 1U] == '/') ||
                                           (saveDir[length - 1U] == '\\'));
  const int written = std::snprintf(out, capacity, "%s%smcp-port", saveDir,
                                    separator ? "" : "/");
  return (written > 0) && (static_cast<std::size_t>(written) < capacity);
}

bool read_mcp_port_file(std::uint16_t *outPort) noexcept {
  char path[600] = {};
  if ((outPort == nullptr) || !mcp_port_file_path(path, sizeof(path))) {
    return false;
  }
  std::FILE *file = nullptr;
#ifdef _WIN32
  if (fopen_s(&file, path, "rb") != 0) {
    file = nullptr;
  }
#else
  file = std::fopen(path, "rb");
#endif
  if (file == nullptr) {
    return false;
  }
  char text[16] = {};
  const std::size_t got = std::fread(text, 1U, sizeof(text) - 1U, file);
  static_cast<void>(std::fclose(file));
  std::size_t digits = 0U;
  while ((digits < got) && (text[digits] >= '0') && (text[digits] <= '9')) {
    ++digits;
  }
  text[digits] = '\0';
  return (digits > 0U) && parse_port_number(text, outPort) && (*outPort != 0U);
}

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
  write_port_file();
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
  char path[600] = {};
  std::uint16_t named = 0U;
  // The file is removed only while it still names this engine's port: a
  // later engine may have taken it over.
  if ((g_listener != kNoSocket) && read_mcp_port_file(&named) &&
      (named == g_port) && mcp_port_file_path(path, sizeof(path))) {
    static_cast<void>(std::remove(path));
  }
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
