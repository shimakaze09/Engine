// The debugger server's test hook: its write to the client's socket, which
// a suite replaces to answer as the socket of a client that has stopped
// reading does, without depending on the kernel's buffer sizes.

#pragma once

#include <cstddef>

#include "engine/core/loopback_socket.h"

namespace engine::scripting {

/// A non-blocking write under core::loopback_send's contract.
using DapSendFn = core::SocketSend (*)(core::SocketHandle socket,
                                       const char *bytes, std::size_t size,
                                       std::size_t *outSent) noexcept;

/// Makes the server write through `send`, or through core::loopback_send
/// again for null. Main thread, between polls.
void dap_set_send(DapSendFn send) noexcept;

} // namespace engine::scripting
