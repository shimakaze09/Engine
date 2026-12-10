// Implements loopback sockets with Winsock 2 on Windows. Winsock is
// started on first use and stays up for the process.

#include "engine/core/loopback_socket.h"

#include "engine/core/logging.h"

#include <cstdio>

#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <winsock2.h>
#include <ws2tcpip.h>

namespace engine::core {

namespace {

/// Starts Winsock once; false when it cannot start.
bool winsock_ready() noexcept {
  static const bool ready = [] {
    WSADATA data{};
    return WSAStartup(MAKEWORD(2, 2), &data) == 0;
  }();
  return ready;
}

sockaddr_in loopback_address(std::uint16_t port) noexcept {
  sockaddr_in address{};
  address.sin_family = AF_INET;
  address.sin_port = htons(port);
  address.sin_addr.s_addr = htonl(INADDR_LOOPBACK);
  return address;
}

bool set_non_blocking(SOCKET socket) noexcept {
  u_long on = 1U;
  return ioctlsocket(socket, FIONBIO, &on) == 0;
}

bool wait_for(SOCKET socket, short events, std::uint32_t timeoutMs) noexcept {
  WSAPOLLFD entry{};
  entry.fd = socket;
  entry.events = events;
  return WSAPoll(&entry, 1U, static_cast<INT>(timeoutMs)) > 0;
}

void log_socket_error(const char *what, std::uint16_t port) noexcept {
  char text[160] = {};
  std::snprintf(text, sizeof(text), "%s 127.0.0.1:%u failed: WSA error %d",
                what, static_cast<unsigned>(port), WSAGetLastError());
  log_message(LogLevel::Warning, "socket", text);
}

SocketHandle to_handle(SOCKET socket) noexcept {
  return static_cast<SocketHandle>(socket);
}

SOCKET from_handle(SocketHandle handle) noexcept {
  return static_cast<SOCKET>(handle);
}

void set_no_delay(SOCKET socket) noexcept {
  BOOL on = TRUE;
  static_cast<void>(setsockopt(socket, IPPROTO_TCP, TCP_NODELAY,
                               reinterpret_cast<const char *>(&on),
                               sizeof(on)));
}

} // namespace

SocketHandle loopback_listen(std::uint16_t port,
                             std::uint16_t *outPort) noexcept {
  if (!winsock_ready()) {
    log_message(LogLevel::Warning, "socket", "Winsock did not start");
    return kNoSocket;
  }
  const SOCKET listener = socket(AF_INET, SOCK_STREAM, IPPROTO_TCP);
  if (listener == INVALID_SOCKET) {
    log_socket_error("opening a socket for", port);
    return kNoSocket;
  }
  // Exclusive, so no other process can bind the same port and take the
  // agent's connections.
  BOOL exclusive = TRUE;
  static_cast<void>(setsockopt(listener, SOL_SOCKET, SO_EXCLUSIVEADDRUSE,
                               reinterpret_cast<const char *>(&exclusive),
                               sizeof(exclusive)));
  sockaddr_in address = loopback_address(port);
  if ((bind(listener, reinterpret_cast<const sockaddr *>(&address),
            sizeof(address)) != 0) ||
      (listen(listener, 4) != 0) || !set_non_blocking(listener)) {
    log_socket_error("listening on", port);
    static_cast<void>(closesocket(listener));
    return kNoSocket;
  }
  int length = sizeof(address);
  if (getsockname(listener, reinterpret_cast<sockaddr *>(&address),
                  &length) != 0) {
    log_socket_error("reading the port of", port);
    static_cast<void>(closesocket(listener));
    return kNoSocket;
  }
  if (outPort != nullptr) {
    *outPort = ntohs(address.sin_port);
  }
  return to_handle(listener);
}

SocketHandle loopback_accept(SocketHandle listener) noexcept {
  if (listener == kNoSocket) {
    return kNoSocket;
  }
  const SOCKET connection = accept(from_handle(listener), nullptr, nullptr);
  if (connection == INVALID_SOCKET) {
    return kNoSocket;
  }
  set_no_delay(connection);
  if (!set_non_blocking(connection)) {
    static_cast<void>(closesocket(connection));
    return kNoSocket;
  }
  return to_handle(connection);
}

SocketHandle loopback_connect(std::uint16_t port,
                              std::uint32_t timeoutMs) noexcept {
  if (!winsock_ready()) {
    return kNoSocket;
  }
  const SOCKET connection = socket(AF_INET, SOCK_STREAM, IPPROTO_TCP);
  if ((connection == INVALID_SOCKET) || !set_non_blocking(connection)) {
    if (connection != INVALID_SOCKET) {
      static_cast<void>(closesocket(connection));
    }
    return kNoSocket;
  }
  const sockaddr_in address = loopback_address(port);
  if (connect(connection, reinterpret_cast<const sockaddr *>(&address),
              sizeof(address)) != 0) {
    int error = 0;
    int length = sizeof(error);
    if ((WSAGetLastError() != WSAEWOULDBLOCK) ||
        !wait_for(connection, POLLWRNORM, timeoutMs) ||
        (getsockopt(connection, SOL_SOCKET, SO_ERROR,
                    reinterpret_cast<char *>(&error), &length) != 0) ||
        (error != 0)) {
      static_cast<void>(closesocket(connection));
      return kNoSocket;
    }
  }
  set_no_delay(connection);
  return to_handle(connection);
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
  const int ask = (capacity > 0x7FFFFFFFU) ? 0x7FFFFFFF
                                           : static_cast<int>(capacity);
  const int got = recv(from_handle(socket), out, ask, 0);
  if (got > 0) {
    *outSize = static_cast<std::size_t>(got);
    return SocketRead::Data;
  }
  if ((got < 0) && (WSAGetLastError() == WSAEWOULDBLOCK)) {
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
  const int ask = (size > 0x7FFFFFFFU) ? 0x7FFFFFFF : static_cast<int>(size);
  const int wrote = send(from_handle(socket), bytes, ask, 0);
  if (wrote > 0) {
    *outSent = static_cast<std::size_t>(wrote);
    return SocketSend::Sent;
  }
  if ((wrote < 0) && (WSAGetLastError() == WSAEWOULDBLOCK)) {
    return SocketSend::Full;
  }
  return SocketSend::Closed;
}

bool loopback_wait_writable(SocketHandle socket,
                            std::uint32_t timeoutMs) noexcept {
  return (socket != kNoSocket) &&
         wait_for(from_handle(socket), POLLWRNORM, timeoutMs);
}

bool loopback_wait_readable(SocketHandle socket,
                            std::uint32_t timeoutMs) noexcept {
  return (socket != kNoSocket) &&
         wait_for(from_handle(socket), POLLRDNORM, timeoutMs);
}

void loopback_close(SocketHandle socket) noexcept {
  if (socket != kNoSocket) {
    static_cast<void>(closesocket(from_handle(socket)));
  }
}

} // namespace engine::core
