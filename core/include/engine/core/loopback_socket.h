// Moves bytes over TCP on the loopback interface (127.0.0.1) only, without
// blocking the frame: how an agent's relay reaches an engine that is
// already running (decision 0027). Nothing here listens on a network
// another machine can reach. One file per OS implements it, as with the
// platform's other OS services.

#pragma once

#include <cstddef>
#include <cstdint>

namespace engine::core {

/// A listening or connected socket; kNoSocket is none.
using SocketHandle = std::intptr_t;
inline constexpr SocketHandle kNoSocket = -1;

/// What one non-blocking read found.
enum class SocketRead : std::uint8_t {
  Data,   ///< Bytes were read.
  Empty,  ///< Nothing has arrived yet.
  Closed, ///< The peer closed, or the connection failed.
};

/// Listens on 127.0.0.1:`port`, or on a free port the OS picks when `port`
/// is 0, and writes the port it bound to `outPort` when not null. The
/// listener never blocks: loopback_accept returns at once. kNoSocket, with
/// a logged reason, when the port is taken or sockets are unavailable (the
/// web). Main thread.
SocketHandle loopback_listen(std::uint16_t port,
                             std::uint16_t *outPort) noexcept;

/// Accepts one waiting connection, set non-blocking; kNoSocket when none
/// is waiting or the accept failed.
SocketHandle loopback_accept(SocketHandle listener) noexcept;

/// Connects to 127.0.0.1:`port` and returns the connection, set
/// non-blocking, or kNoSocket when nothing listens there. Waits for the
/// connection to complete, at most `timeoutMs` milliseconds.
SocketHandle loopback_connect(std::uint16_t port,
                              std::uint32_t timeoutMs) noexcept;

/// Reads what has arrived, up to `capacity` bytes, without waiting, and
/// sets `*outSize` to the bytes read (0 unless Data).
SocketRead loopback_read(SocketHandle socket, char *out, std::size_t capacity,
                         std::size_t *outSize) noexcept;

/// What one non-blocking send found.
enum class SocketSend : std::uint8_t {
  Sent,   ///< Some of the bytes were sent.
  Full,   ///< The socket's buffer is full; wait for it to drain.
  Closed, ///< The peer closed, or the connection failed.
};

/// Sends what the socket takes now of `size` bytes, without waiting, and
/// sets `*outSent` to the bytes sent (0 unless Sent). For a writer that
/// keeps its own time budget; loopback_write is the one that waits.
SocketSend loopback_send(SocketHandle socket, const char *bytes,
                         std::size_t size, std::size_t *outSent) noexcept;

/// Waits until `socket` can take more bytes or closes, at most `timeoutMs`
/// milliseconds; true when a send would not find it Full.
bool loopback_wait_writable(SocketHandle socket,
                            std::uint32_t timeoutMs) noexcept;

/// Writes all `size` bytes, waiting for the peer to drain its side each
/// time the socket's buffer is full, at most `timeoutMs` milliseconds per
/// wait. False when the peer closed, the connection failed or a wait ran
/// out; the caller then closes it. Portable: built on loopback_send and
/// loopback_wait_writable (loopback_socket.cpp).
bool loopback_write(SocketHandle socket, const char *bytes, std::size_t size,
                    std::uint32_t timeoutMs) noexcept;

/// Waits until `socket` has bytes to read or closes, at most `timeoutMs`
/// milliseconds; true when a read would not find it Empty. For a relay
/// that has nothing to do until either side speaks.
bool loopback_wait_readable(SocketHandle socket,
                            std::uint32_t timeoutMs) noexcept;

/// Closes a listener or connection; kNoSocket is ignored.
void loopback_close(SocketHandle socket) noexcept;

} // namespace engine::core
