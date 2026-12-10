// Implements the portable half of the loopback socket API: writing a
// whole message, built on each OS file's non-blocking send and its wait for
// the socket to drain, so the loop is written once.

#include "engine/core/loopback_socket.h"

namespace engine::core {

bool loopback_write(SocketHandle socket, const char *bytes, std::size_t size,
                    std::uint32_t timeoutMs) noexcept {
  if ((socket == kNoSocket) || ((bytes == nullptr) && (size > 0U))) {
    return false;
  }
  std::size_t sent = 0U;
  while (sent < size) {
    std::size_t wrote = 0U;
    const SocketSend result =
        loopback_send(socket, bytes + sent, size - sent, &wrote);
    if (result == SocketSend::Sent) {
      sent += wrote;
      continue;
    }
    if ((result == SocketSend::Full) &&
        loopback_wait_writable(socket, timeoutMs)) {
      continue;
    }
    return false;
  }
  return true;
}

} // namespace engine::core
