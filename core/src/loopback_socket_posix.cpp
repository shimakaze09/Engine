// Implements loopback sockets with BSD sockets for every non-Windows
// target. The web has no sockets: there every call fails.

#include "engine/core/loopback_socket.h"

#include "engine/core/logging.h"

#include <cerrno>
#include <cstdio>
#include <cstring>

#if !defined(__EMSCRIPTEN__)
#include <arpa/inet.h>
#include <fcntl.h>
#include <netinet/in.h>
#include <netinet/tcp.h>
#include <poll.h>
#include <sys/socket.h>
#include <unistd.h>
#endif

namespace engine::core {

#if defined(__EMSCRIPTEN__)

SocketHandle loopback_listen(std::uint16_t, std::uint16_t *) noexcept {
  log_message(LogLevel::Warning, "socket", "the web has no sockets");
  return kNoSocket;
}
SocketHandle loopback_accept(SocketHandle) noexcept { return kNoSocket; }
SocketHandle loopback_connect(std::uint16_t, std::uint32_t) noexcept {
  return kNoSocket;
}
SocketRead loopback_read(SocketHandle, char *, std::size_t,
                         std::size_t *outSize) noexcept {
  if (outSize != nullptr) {
    *outSize = 0U;
  }
  return SocketRead::Closed;
}
SocketSend loopback_send(SocketHandle, const char *, std::size_t,
                         std::size_t *outSent) noexcept {
  if (outSent != nullptr) {
    *outSent = 0U;
  }
  return SocketSend::Closed;
}
bool loopback_wait_writable(SocketHandle, std::uint32_t) noexcept {
  return false;
}
bool loopback_wait_readable(SocketHandle, std::uint32_t) noexcept {
  return false;
}
void loopback_close(SocketHandle) noexcept {}

#else

namespace {

/// The loopback address, port `port`.
sockaddr_in loopback_address(std::uint16_t port) noexcept {
  sockaddr_in address{};
  address.sin_family = AF_INET;
  address.sin_port = htons(port);
  address.sin_addr.s_addr = htonl(INADDR_LOOPBACK);
  return address;
}

bool set_non_blocking(int fd) noexcept {
  const int flags = ::fcntl(fd, F_GETFL, 0);
  return (flags >= 0) && (::fcntl(fd, F_SETFL, flags | O_NONBLOCK) == 0);
}

/// A socket whose writes to a closed peer return EPIPE rather than raise
/// SIGPIPE, which would end the process. Linux asks per send
/// (MSG_NOSIGNAL); Apple sets it on the socket.
int new_socket() noexcept {
  const int fd = ::socket(AF_INET, SOCK_STREAM, 0);
#if defined(__APPLE__)
  if (fd >= 0) {
    int on = 1;
    static_cast<void>(
        ::setsockopt(fd, SOL_SOCKET, SO_NOSIGPIPE, &on, sizeof(on)));
  }
#endif
  return fd;
}

#if defined(MSG_NOSIGNAL)
constexpr int kSendFlags = MSG_NOSIGNAL;
#else
constexpr int kSendFlags = 0;
#endif

/// Waits for `events` on `fd`, at most `timeoutMs`; true when they came.
bool wait_for(int fd, short events, std::uint32_t timeoutMs) noexcept {
  pollfd entry{fd, events, 0};
  int ready = 0;
  do {
    ready = ::poll(&entry, 1, static_cast<int>(timeoutMs));
  } while ((ready < 0) && (errno == EINTR));
  return ready > 0;
}

void log_socket_error(const char *what, std::uint16_t port) noexcept {
  char text[160] = {};
  std::snprintf(text, sizeof(text), "%s 127.0.0.1:%u failed: %s", what,
                static_cast<unsigned>(port), std::strerror(errno));
  log_message(LogLevel::Warning, "socket", text);
}

} // namespace

SocketHandle loopback_listen(std::uint16_t port,
                             std::uint16_t *outPort) noexcept {
  const int fd = new_socket();
  if (fd < 0) {
    log_socket_error("opening a socket for", port);
    return kNoSocket;
  }
  int on = 1;
  static_cast<void>(
      ::setsockopt(fd, SOL_SOCKET, SO_REUSEADDR, &on, sizeof(on)));
  sockaddr_in address = loopback_address(port);
  if ((::bind(fd, reinterpret_cast<const sockaddr *>(&address),
              sizeof(address)) != 0) ||
      (::listen(fd, 4) != 0) || !set_non_blocking(fd)) {
    log_socket_error("listening on", port);
    static_cast<void>(::close(fd));
    return kNoSocket;
  }
  socklen_t length = sizeof(address);
  if (::getsockname(fd, reinterpret_cast<sockaddr *>(&address), &length) !=
      0) {
    log_socket_error("reading the port of", port);
    static_cast<void>(::close(fd));
    return kNoSocket;
  }
  if (outPort != nullptr) {
    *outPort = ntohs(address.sin_port);
  }
  return static_cast<SocketHandle>(fd);
}

SocketHandle loopback_accept(SocketHandle listener) noexcept {
  if (listener == kNoSocket) {
    return kNoSocket;
  }
  const int fd = ::accept(static_cast<int>(listener), nullptr, nullptr);
  if (fd < 0) {
    return kNoSocket;
  }
#if defined(__APPLE__)
  int on = 1;
  static_cast<void>(
      ::setsockopt(fd, SOL_SOCKET, SO_NOSIGPIPE, &on, sizeof(on)));
#endif
  int noDelay = 1;
  static_cast<void>(
      ::setsockopt(fd, IPPROTO_TCP, TCP_NODELAY, &noDelay, sizeof(noDelay)));
  if (!set_non_blocking(fd)) {
    static_cast<void>(::close(fd));
    return kNoSocket;
  }
  return static_cast<SocketHandle>(fd);
}

SocketHandle loopback_connect(std::uint16_t port,
                              std::uint32_t timeoutMs) noexcept {
  const int fd = new_socket();
  if ((fd < 0) || !set_non_blocking(fd)) {
    if (fd >= 0) {
      static_cast<void>(::close(fd));
    }
    return kNoSocket;
  }
  const sockaddr_in address = loopback_address(port);
  if (::connect(fd, reinterpret_cast<const sockaddr *>(&address),
                sizeof(address)) != 0) {
    int error = 0;
    socklen_t length = sizeof(error);
    if ((errno != EINPROGRESS) || !wait_for(fd, POLLOUT, timeoutMs) ||
        (::getsockopt(fd, SOL_SOCKET, SO_ERROR, &error, &length) != 0) ||
        (error != 0)) {
      static_cast<void>(::close(fd));
      return kNoSocket;
    }
  }
  int noDelay = 1;
  static_cast<void>(
      ::setsockopt(fd, IPPROTO_TCP, TCP_NODELAY, &noDelay, sizeof(noDelay)));
  return static_cast<SocketHandle>(fd);
}

SocketRead loopback_read(SocketHandle socket, char *out, std::size_t capacity,
                         std::size_t *outSize) noexcept {
  if (outSize != nullptr) {
    *outSize = 0U;
  }
  if ((socket == kNoSocket) || (out == nullptr) || (capacity == 0U) ||
      (outSize == nullptr)) {
    return SocketRead::Closed;
  }
  const ssize_t got = ::recv(static_cast<int>(socket), out, capacity, 0);
  if (got > 0) {
    *outSize = static_cast<std::size_t>(got);
    return SocketRead::Data;
  }
  if ((got < 0) &&
      ((errno == EAGAIN) || (errno == EWOULDBLOCK) || (errno == EINTR))) {
    return SocketRead::Empty;
  }
  return SocketRead::Closed;
}

SocketSend loopback_send(SocketHandle socket, const char *bytes,
                         std::size_t size, std::size_t *outSent) noexcept {
  if (outSent != nullptr) {
    *outSent = 0U;
  }
  if ((socket == kNoSocket) || (bytes == nullptr) || (outSent == nullptr)) {
    return SocketSend::Closed;
  }
  ssize_t wrote = 0;
  do {
    wrote = ::send(static_cast<int>(socket), bytes, size, kSendFlags);
  } while ((wrote < 0) && (errno == EINTR));
  if (wrote > 0) {
    *outSent = static_cast<std::size_t>(wrote);
    return SocketSend::Sent;
  }
  if ((wrote < 0) && ((errno == EAGAIN) || (errno == EWOULDBLOCK))) {
    return SocketSend::Full;
  }
  return SocketSend::Closed;
}

bool loopback_wait_writable(SocketHandle socket,
                            std::uint32_t timeoutMs) noexcept {
  return (socket != kNoSocket) &&
         wait_for(static_cast<int>(socket), POLLOUT, timeoutMs);
}

bool loopback_wait_readable(SocketHandle socket,
                            std::uint32_t timeoutMs) noexcept {
  return (socket != kNoSocket) &&
         wait_for(static_cast<int>(socket), POLLIN, timeoutMs);
}

void loopback_close(SocketHandle socket) noexcept {
  if (socket != kNoSocket) {
    static_cast<void>(::close(static_cast<int>(socket)));
  }
}

#endif

} // namespace engine::core
