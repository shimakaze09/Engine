// Checks MCP's socket transport (mcp_socket_start, issue #1327) as a relay
// meets it, in one process: a client connects to the served port, sends
// initialize and ping, and reads one response line each, answered by
// mcp_pump as the run loop calls it. While a hold is installed nothing is
// answered; once released the waiting message is. A client that leaves
// ends only its connection: a second client is served on the same port.
// Pumps are bounded counts, each waiting a bounded time for the reply.

#include "engine/core/loopback_socket.h"
#include "engine/core/mcp_server.h"

#include <cstdio>
#include <cstring>

namespace {

using namespace engine::core;

int g_failures = 0;
bool g_hold = false;

void expect(bool condition, const char *what) noexcept {
  if (!condition) {
    std::fprintf(stderr, "FAIL: %s\n", what);
    ++g_failures;
  }
}

constexpr std::uint32_t kWaitMs = 200U;
/// Pumps a reply may take: the server accepts on one, reads and answers on
/// the next; the rest is room for a slow machine's loopback.
constexpr int kMaxPumps = 50;

bool holding(void *) noexcept { return g_hold; }

/// Pumps until a full line arrives on `client`, into `out`; false when
/// none came within kMaxPumps.
bool pump_for_line(SocketHandle client, char *out, std::size_t capacity) noexcept {
  std::size_t have = 0U;
  for (int pump = 0; pump < kMaxPumps; ++pump) {
    mcp_pump();
    if (!loopback_wait_readable(client, kWaitMs)) {
      continue;
    }
    std::size_t got = 0U;
    if (loopback_read(client, out + have, capacity - 1U - have, &got) ==
        SocketRead::Closed) {
      return false;
    }
    have += got;
    out[have] = '\0';
    if (std::strchr(out, '\n') != nullptr) {
      return true;
    }
  }
  return false;
}

bool send(SocketHandle client, const char *line) noexcept {
  return loopback_write(client, line, std::strlen(line), kWaitMs);
}

} // namespace

int main() {
  expect(mcp_socket_start(0U), "the socket transport starts");
  const std::uint16_t port = mcp_socket_port();
  expect(port != 0U, "it reports the port it bound");
  expect(!mcp_socket_start(0U), "a second start is refused");

  SocketHandle client = loopback_connect(port, 5000U);
  expect(client != kNoSocket, "a client connects");
  char line[4096] = {};
  expect(send(client,
              "{\"jsonrpc\":\"2.0\",\"id\":1,\"method\":\"initialize\","
              "\"params\":{\"protocolVersion\":\"2025-06-18\"}}\n") &&
             pump_for_line(client, line, sizeof(line)) &&
             (std::strstr(line, "\"protocolVersion\":\"2025-06-18\"") !=
              nullptr) &&
             (std::strstr(line, "\"id\":1") != nullptr),
         "initialize is answered over the socket");

  // A hold keeps the next message waiting until it is released.
  mcp_set_hold(&holding, nullptr);
  g_hold = true;
  std::memset(line, 0, sizeof(line));
  expect(send(client, "{\"jsonrpc\":\"2.0\",\"id\":2,\"method\":\"ping\"}\n"),
         "ping is sent");
  for (int pump = 0; pump < 5; ++pump) {
    mcp_pump();
  }
  expect(!loopback_wait_readable(client, kWaitMs),
         "nothing is answered while held");
  g_hold = false;
  expect(pump_for_line(client, line, sizeof(line)) &&
             (std::strstr(line, "\"id\":2") != nullptr),
         "the held message is answered once released");
  mcp_set_hold(nullptr, nullptr);

  // The client leaves; the next one is served on the same port.
  loopback_close(client);
  for (int pump = 0; pump < 5; ++pump) {
    mcp_pump();
  }
  client = loopback_connect(port, 5000U);
  std::memset(line, 0, sizeof(line));
  expect((client != kNoSocket) &&
             send(client,
                  "{\"jsonrpc\":\"2.0\",\"id\":\"again\",\"method\":\"ping\"}\n") &&
             pump_for_line(client, line, sizeof(line)) &&
             (std::strstr(line, "\"id\":\"again\"") != nullptr),
         "a second client is served after the first leaves");
  loopback_close(client);

  mcp_socket_stop();
  expect(mcp_socket_port() == 0U, "stopping releases the port");

  if (g_failures != 0) {
    std::fprintf(stderr, "%d MCP socket check(s) failed\n", g_failures);
    return 1;
  }
  std::printf("MCP socket checks passed\n");
  return 0;
}
