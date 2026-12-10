// Checks the loopback socket (loopback_socket.h) the MCP socket transport
// and its relay use, end to end on 127.0.0.1:
// - a listener on port 0 gets a free port, and a second listener on that
//   port is refused while the first holds it;
// - a client connects, the listener accepts it, and bytes cross both
//   ways intact; a read with nothing waiting is Empty, never a wait;
// - a peer that closes reads as Closed, and connecting to a port nothing
//   listens on fails rather than waits.
// Waits are bounded by loopback_wait_readable's timeout, never a clock.

#include "engine/core/loopback_socket.h"

#include <cstdio>
#include <cstring>

namespace {

using namespace engine::core;

int g_failures = 0;

void expect(bool condition, const char *what) noexcept {
  if (!condition) {
    std::fprintf(stderr, "FAIL: %s\n", what);
    ++g_failures;
  }
}

/// Generous for a loopback hop; only a broken socket ever waits it out.
constexpr std::uint32_t kWaitMs = 5000U;

/// Reads exactly `size` bytes from `socket` into `out`; false if it closed
/// or nothing came within the wait.
bool read_exactly(SocketHandle socket, char *out, std::size_t size) noexcept {
  std::size_t have = 0U;
  while (have < size) {
    if (!loopback_wait_readable(socket, kWaitMs)) {
      return false;
    }
    std::size_t got = 0U;
    const SocketRead read = loopback_read(socket, out + have, size - have, &got);
    if (read == SocketRead::Closed) {
      return false;
    }
    have += got;
  }
  return true;
}

} // namespace

int main() {
  std::uint16_t port = 0U;
  const SocketHandle listener = loopback_listen(0U, &port);
  expect((listener != kNoSocket) && (port != 0U),
         "a listener on port 0 gets a free port");
  expect(loopback_listen(port, nullptr) == kNoSocket,
         "a second listener on a held port is refused");
  expect(loopback_accept(listener) == kNoSocket,
         "accept with nobody waiting returns at once");

  const SocketHandle client = loopback_connect(port, kWaitMs);
  expect(client != kNoSocket, "a client connects");
  expect(loopback_wait_readable(listener, kWaitMs),
         "the listener sees the waiting connection");
  const SocketHandle server = loopback_accept(listener);
  expect(server != kNoSocket, "the listener accepts it");

  char buffer[64] = {};
  std::size_t got = 99U;
  expect((loopback_read(server, buffer, sizeof(buffer), &got) ==
          SocketRead::Empty) &&
             (got == 0U),
         "a read with nothing waiting is Empty");

  constexpr char kHello[] = "hello, engine\n";
  expect(loopback_write(client, kHello, sizeof(kHello) - 1U, kWaitMs),
         "the client writes");
  expect(read_exactly(server, buffer, sizeof(kHello) - 1U) &&
             (std::memcmp(buffer, kHello, sizeof(kHello) - 1U) == 0),
         "the server reads what the client wrote");

  constexpr char kReply[] = "{\"ok\":true}\n";
  std::memset(buffer, 0, sizeof(buffer));
  expect(loopback_write(server, kReply, sizeof(kReply) - 1U, kWaitMs) &&
             read_exactly(client, buffer, sizeof(kReply) - 1U) &&
             (std::memcmp(buffer, kReply, sizeof(kReply) - 1U) == 0),
         "the client reads what the server wrote");

  loopback_close(client);
  expect(loopback_wait_readable(server, kWaitMs) &&
             (loopback_read(server, buffer, sizeof(buffer), &got) ==
              SocketRead::Closed),
         "a peer that closes reads as Closed");
  loopback_close(server);
  loopback_close(listener);

  expect(loopback_connect(port, kWaitMs) == kNoSocket,
         "connecting to a port nobody listens on fails");

  if (g_failures != 0) {
    std::fprintf(stderr, "%d loopback socket check(s) failed\n", g_failures);
    return 1;
  }
  std::printf("loopback socket checks passed\n");
  return 0;
}
