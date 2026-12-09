// DAP (Debug Adapter Protocol) server for Lua debugging.
// Implements a subset of the DAP specification over TCP with JSON messages.
// https://microsoft.github.io/debug-adapter-protocol/

#include "engine/scripting/dap_server.h"

#include "debug_bindings.h"
#include "debug_stop_handler.h"

#include "engine/scripting/debugger.h"

extern "C" {
#include "lauxlib.h"
#include "lua.h"
}

#include <cstdint>
#include <cstdio>
#include <cstring>
#include <limits>
#include <memory>
#include <new>

#include "engine/core/json.h"
#include "engine/core/logging.h"

// ---------- Platform socket abstraction ----------

#if defined(_WIN32)
#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <winsock2.h>
#include <ws2tcpip.h>
using SocketHandle = SOCKET;
static constexpr SocketHandle kBadSocket = INVALID_SOCKET;

/// Tracks process socket startup for the Windows DAP transport.
struct PlatformSocketState final {
  bool wsaInitialized = false;
};

/// Returns Windows socket startup state for the DAP transport.
static PlatformSocketState &platform_socket_state() noexcept {
  static PlatformSocketState state{};
  return state;
}

static bool platform_init_sockets() noexcept {
  PlatformSocketState &state = platform_socket_state();
  if (state.wsaInitialized) {
    return true;
  }
  WSADATA wsa{};
  if (WSAStartup(MAKEWORD(2, 2), &wsa) != 0) {
    return false;
  }
  state.wsaInitialized = true;
  return true;
}

static void platform_shutdown_sockets() noexcept {
  PlatformSocketState &state = platform_socket_state();
  if (state.wsaInitialized) {
    WSACleanup();
    state.wsaInitialized = false;
  }
}

static void platform_close_socket(SocketHandle s) noexcept {
  if (s != kBadSocket) {
    closesocket(s);
  }
}

static bool platform_set_nonblocking(SocketHandle s) noexcept {
  unsigned long mode = 1;
  return ioctlsocket(s, static_cast<long>(FIONBIO), &mode) == 0;
}

static bool platform_set_blocking(SocketHandle s) noexcept {
  unsigned long mode = 0;
  return ioctlsocket(s, static_cast<long>(FIONBIO), &mode) == 0;
}

static bool platform_send_would_block() noexcept {
  return WSAGetLastError() == WSAEWOULDBLOCK;
}

static bool platform_wait_writable(SocketHandle s, int timeoutMs) noexcept {
  fd_set wfds;
  FD_ZERO(&wfds);
  FD_SET(s, &wfds);
  timeval tv{};
  tv.tv_sec = timeoutMs / 1000;
  tv.tv_usec = (timeoutMs % 1000) * 1000;
  return select(0, nullptr, &wfds, nullptr, &tv) > 0;
}

#else
#include <errno.h>
#include <fcntl.h>
#include <netinet/in.h>
#include <sys/select.h>
#include <sys/socket.h>
#include <sys/time.h>
#include <unistd.h>
using SocketHandle = int;
static constexpr SocketHandle kBadSocket = -1;

static bool platform_init_sockets() noexcept { return true; }
static void platform_shutdown_sockets() noexcept {}

static void platform_close_socket(SocketHandle s) noexcept {
  if (s != kBadSocket) {
    close(s);
  }
}

static bool platform_set_nonblocking(SocketHandle s) noexcept {
  const int flags = fcntl(s, F_GETFL, 0);
  return fcntl(s, F_SETFL, flags | O_NONBLOCK) != -1;
}

static bool platform_set_blocking(SocketHandle s) noexcept {
  const int flags = fcntl(s, F_GETFL, 0);
  return fcntl(s, F_SETFL, flags & ~O_NONBLOCK) != -1;
}

static bool platform_send_would_block() noexcept {
  return (errno == EAGAIN) || (errno == EWOULDBLOCK);
}

static bool platform_wait_writable(SocketHandle s, int timeoutMs) noexcept {
  fd_set wfds;
  FD_ZERO(&wfds);
  FD_SET(s, &wfds);
  timeval tv{};
  tv.tv_sec = timeoutMs / 1000;
  tv.tv_usec = (timeoutMs % 1000) * 1000;
  return select(s + 1, nullptr, &wfds, nullptr, &tv) > 0;
}

#endif

namespace engine::scripting {

namespace {

// ---------- Server state ----------

static constexpr std::size_t kRecvBufferSize = 64U * 1024U;

/// Owns the active DAP transport session and buffered protocol state.
struct DapServerState final {
  SocketHandle listenSocket = kBadSocket;
  SocketHandle clientSocket = kBadSocket;
  int seq = 1;
  char recvBuffer[kRecvBufferSize]{};
  std::size_t recvUsed = 0U;
};

enum class DapMessageExtractResult : std::uint8_t {
  NeedMore,
  Complete,
  Invalid,
};

/// Returns the default DAP server instance used by the legacy API wrappers.
DapServerState &dap_server_state() noexcept {
  static DapServerState state{};
  return state;
}

/// Clears buffered client input for the active DAP session.
void reset_recv_buffer(DapServerState &state) noexcept {
  state.recvUsed = 0U;
  std::memset(state.recvBuffer, 0, sizeof(state.recvBuffer));
}

/// Closes the current DAP client connection and clears session input.
void close_dap_client(DapServerState &state) noexcept {
  if (state.clientSocket != kBadSocket) {
    platform_close_socket(state.clientSocket);
    state.clientSocket = kBadSocket;
  }
  reset_recv_buffer(state);
}

/// Closes the current DAP listening socket.
void close_dap_listener(DapServerState &state) noexcept {
  if (state.listenSocket != kBadSocket) {
    platform_close_socket(state.listenSocket);
    state.listenSocket = kBadSocket;
  }
}

/// Resets all DAP server-owned transport state to a fresh stopped session.
void reset_dap_server_state(DapServerState &state) noexcept {
  close_dap_client(state);
  close_dap_listener(state);
  state.seq = 1;
  reset_recv_buffer(state);
}

// ---------- Utility: JSON response helpers ----------

// Write a minimal DAP response header into a JsonWriter.
void write_response_header(core::JsonWriter &w, int requestSeq,
                           const char *command, bool success) noexcept {
  DapServerState &state = dap_server_state();
  w.begin_object();
  w.write_uint("seq", static_cast<std::uint32_t>(state.seq++));
  w.write_string("type", "response");
  w.write_uint("request_seq", static_cast<std::uint32_t>(requestSeq));
  w.write_bool("success", success);
  w.write_string("command", command);
}

/// Writes event header data.
void write_event_header(core::JsonWriter &w, const char *event) noexcept {
  DapServerState &state = dap_server_state();
  w.begin_object();
  w.write_uint("seq", static_cast<std::uint32_t>(state.seq++));
  w.write_string("type", "event");
  w.write_string("event", event);
}

// ---------- Transport ----------

// A frame is written whole or the client is dropped: the socket is
// non-blocking, so a large response (a variables tree) could stop at
// EAGAIN half way and leave a torn frame the client cannot recover from.
// A stalled client is waited on within this budget per frame, then closed.
constexpr int kSendBudgetMs = 1000;
constexpr int kSendWaitSliceMs = 50;
int g_injectedWouldBlocks = 0;
// The injection fires only once a frame's first write has gone out, so
// the forced short write lands mid-frame, where a torn frame would show.
bool g_injectionArmed = false;

/// Sends every byte, waiting for the socket to drain while `budgetMs`
/// lasts; false on a hard error or when the budget is spent.
bool send_all_bounded(SocketHandle s, const char *data, std::size_t len,
                      int *budgetMs) noexcept {
  std::size_t sent = 0U;
  while (sent < len) {
    if (g_injectionArmed && (g_injectedWouldBlocks > 0)) {
      --g_injectedWouldBlocks;
      if (*budgetMs <= 0) {
        return false;
      }
      *budgetMs -= kSendWaitSliceMs;
      static_cast<void>(platform_wait_writable(s, kSendWaitSliceMs));
      continue;
    }
    const auto n = send(s, data + sent, static_cast<int>(len - sent), 0);
    if (n > 0) {
      sent += static_cast<std::size_t>(n);
      g_injectionArmed = true;
      continue;
    }
    if ((n < 0) && platform_send_would_block() && (*budgetMs > 0)) {
      *budgetMs -= kSendWaitSliceMs;
      static_cast<void>(platform_wait_writable(s, kSendWaitSliceMs));
      continue;
    }
    return false;
  }
  return true;
}

bool send_dap_message(const char *json, std::size_t len) noexcept {
  DapServerState &state = dap_server_state();
  if (state.clientSocket == kBadSocket) {
    return false;
  }
  char header[64]{};
  const int headerLen =
      std::snprintf(header, sizeof(header), "Content-Length: %zu\r\n\r\n", len);
  if (headerLen <= 0) {
    return false;
  }
  int budgetMs = kSendBudgetMs;
  g_injectionArmed = false;
  if (!send_all_bounded(state.clientSocket, header,
                        static_cast<std::size_t>(headerLen), &budgetMs) ||
      !send_all_bounded(state.clientSocket, json, len, &budgetMs)) {
    core::log_message(core::LogLevel::Warning, "dap",
                      "DAP client did not accept a response in time; the "
                      "session is closed so the protocol cannot desync");
    close_dap_client(state);
    return false;
  }
  return true;
}

bool send_json_writer(core::JsonWriter &w) noexcept {
  if (w.failed()) {
    return false;
  }
  return send_dap_message(w.result(), w.result_size());
}

// Try to extract a complete DAP message from the receive buffer.
// If successful, *outBody points into the receive buffer at the JSON start,
// *outBodyLen is the JSON length, and *outConsumed is the frame size.
DapMessageExtractResult try_extract_message(const char **outBody,
                                            std::size_t *outBodyLen,
                                            std::size_t *outConsumed) noexcept {
  if ((outBody == nullptr) || (outBodyLen == nullptr) ||
      (outConsumed == nullptr)) {
    return DapMessageExtractResult::Invalid;
  }

  *outBody = nullptr;
  *outBodyLen = 0U;
  *outConsumed = 0U;

  DapServerState &state = dap_server_state();
  const char *haystack = state.recvBuffer;
  const char *needle = "Content-Length: ";
  const std::size_t needleLen = 16U;
  const char *found = nullptr;
  if (state.recvUsed >= needleLen) {
    for (std::size_t i = 0U; i <= state.recvUsed - needleLen; ++i) {
      if (std::memcmp(haystack + i, needle, needleLen) == 0) {
        found = haystack + i;
        break;
      }
    }
  }
  if (found == nullptr) {
    return DapMessageExtractResult::NeedMore;
  }

  const char *sep = nullptr;
  const std::size_t remaining =
      state.recvUsed - static_cast<std::size_t>(found - state.recvBuffer);
  for (std::size_t i = 0U; i + 3U < remaining; ++i) {
    if (found[i] == '\r' && found[i + 1] == '\n' && found[i + 2] == '\r' &&
        found[i + 3] == '\n') {
      sep = found + i;
      break;
    }
  }
  if (sep == nullptr) {
    return DapMessageExtractResult::NeedMore;
  }

  // Parse after the full header is present so malformed lengths can be
  // rejected instead of being treated as incomplete frames forever.
  const char *p = found + needleLen;
  while ((*p == ' ') || (*p == '\t')) {
    ++p;
  }

  std::size_t contentLength = 0U;
  bool sawDigit = false;
  while ((*p >= '0') && (*p <= '9')) {
    const std::size_t digit = static_cast<std::size_t>(*p - '0');
    if (contentLength >
        (std::numeric_limits<std::size_t>::max() - digit) / 10U) {
      return DapMessageExtractResult::Invalid;
    }
    contentLength = (contentLength * 10U) + digit;
    sawDigit = true;
    ++p;
  }

  while ((*p == ' ') || (*p == '\t')) {
    ++p;
  }

  if (!sawDigit || (contentLength == 0U) || (*p != '\r')) {
    return DapMessageExtractResult::Invalid;
  }

  const char *bodyStart = sep + 4;
  const std::size_t headerSize =
      static_cast<std::size_t>(bodyStart - state.recvBuffer);
  if ((headerSize > kRecvBufferSize) ||
      (contentLength > (kRecvBufferSize - headerSize))) {
    return DapMessageExtractResult::Invalid;
  }

  if (contentLength > (state.recvUsed - headerSize)) {
    return DapMessageExtractResult::NeedMore;
  }

  *outBody = bodyStart;
  *outBodyLen = contentLength;
  *outConsumed = headerSize + contentLength;
  return DapMessageExtractResult::Complete;
}

// Receive data from the client into the recv buffer.
// Returns false if the connection was closed.
bool recv_into_buffer() noexcept {
  DapServerState &state = dap_server_state();
  if (state.clientSocket == kBadSocket) {
    return false;
  }
  if (state.recvUsed >= kRecvBufferSize) {
    return false;
  }
  const auto n = recv(state.clientSocket, state.recvBuffer + state.recvUsed,
                      static_cast<int>(kRecvBufferSize - state.recvUsed), 0);
  if (n <= 0) {
    return false;
  }
  state.recvUsed += static_cast<std::size_t>(n);
  return true;
}

// Consume bytes from the front of the recv buffer.
void consume_recv_buffer(std::size_t count) noexcept {
  DapServerState &state = dap_server_state();
  if (count >= state.recvUsed) {
    reset_recv_buffer(state);
  } else {
    std::memmove(state.recvBuffer, state.recvBuffer + count,
                 state.recvUsed - count);
    state.recvUsed -= count;
  }
}

// ---------- DAP command handlers ----------

void handle_initialize(int requestSeq) noexcept {
  core::JsonWriter w;
  write_response_header(w, requestSeq, "initialize", true);
  w.write_key("body");
  w.begin_object();
  w.write_bool("supportsConfigurationDoneRequest", true);
  w.write_bool("supportsEvaluateForHovers", true);
  w.end_object();
  w.end_object();
  send_json_writer(w);

  core::JsonWriter ev;
  write_event_header(ev, "initialized");
  ev.end_object();
  send_json_writer(ev);
}

void handle_launch(int requestSeq) noexcept {
  core::JsonWriter w;
  write_response_header(w, requestSeq, "launch", true);
  w.end_object();
  send_json_writer(w);
}

void handle_configuration_done(int requestSeq) noexcept {
  core::JsonWriter w;
  write_response_header(w, requestSeq, "configurationDone", true);
  w.end_object();
  send_json_writer(w);
}

// Replaces one source's breakpoints with the incoming list; other
// sources' breakpoints survive (DAP per-source semantics).
void handle_set_breakpoints(int requestSeq, const core::JsonParser &parser,
                            const core::JsonValue &args) noexcept {
  const core::JsonValue *srcObj = parser.get_object_field(args, "source");
  const char *sourcePath = nullptr;
  std::size_t sourcePathLen = 0U;
  if (srcObj != nullptr) {
    const core::JsonValue *pathVal = parser.get_object_field(*srcObj, "path");
    if (pathVal != nullptr) {
      parser.as_string(*pathVal, &sourcePath, &sourcePathLen);
    }
  }

  const core::JsonValue *bpArray = parser.get_object_field(args, "breakpoints");

  char srcPath[256]{};
  if (sourcePath != nullptr && sourcePathLen > 0U) {
    const std::size_t copyLen = sourcePathLen < sizeof(srcPath) - 1U
                                    ? sourcePathLen
                                    : sizeof(srcPath) - 1U;
    std::memcpy(srcPath, sourcePath, copyLen);
  }

  debugger_clear_breakpoints_for_source(srcPath);

  core::JsonWriter w;
  write_response_header(w, requestSeq, "setBreakpoints", true);
  w.write_key("body");
  w.begin_object();
  w.begin_array("breakpoints");

  // The client decides the list length, so it is walked by value: the
  // parser's pointer scratch would run out part way through a long list
  // and the rest would silently read as absent. Each entry reports
  // whether the debugger actually holds it, so a list past the breakpoint
  // store's capacity answers verified:false instead of claiming success.
  if (bpArray != nullptr) {
    const std::size_t count = parser.array_size(*bpArray);
    for (std::size_t i = 0U; i < count; ++i) {
      core::JsonValue bp{};
      if (!parser.get_array_element(*bpArray, i, &bp)) {
        continue;
      }
      core::JsonValue lineVal{};
      std::uint32_t line = 0U;
      if (parser.get_object_field(bp, "line", &lineVal)) {
        parser.as_uint(lineVal, &line);
      }
      const bool verified =
          debugger_add_breakpoint(srcPath, static_cast<int>(line));
      w.begin_object();
      w.write_bool("verified", verified);
      w.write_uint("line", line);
      w.end_object();
    }
  }

  w.end_array();
  w.end_object();
  w.end_object();
  send_json_writer(w);
}

void handle_threads(int requestSeq) noexcept {
  core::JsonWriter w;
  write_response_header(w, requestSeq, "threads", true);
  w.write_key("body");
  w.begin_object();
  w.begin_array("threads");
  w.begin_object();
  w.write_uint("id", 1U);
  w.write_string("name", "main");
  w.end_object();
  w.end_array();
  w.end_object();
  w.end_object();
  send_json_writer(w);
}

void handle_stack_trace(int requestSeq, lua_State *L) noexcept {
  core::JsonWriter w;
  write_response_header(w, requestSeq, "stackTrace", true);
  w.write_key("body");
  w.begin_object();
  w.begin_array("stackFrames");

  if (L != nullptr) {
    lua_Debug ar{};
    int depth = 0;
    while (lua_getstack(L, depth, &ar) != 0) {
      lua_getinfo(L, "Sln", &ar);
      const char *name = (ar.name != nullptr) ? ar.name : "<unknown>";
      const char *source = (ar.source != nullptr) ? ar.source : "?";
      if (source[0] == '@') {
        ++source;
      }

      w.begin_object();
      w.write_uint("id", static_cast<std::uint32_t>(depth));
      w.write_string("name", name);
      w.write_key("source");
      w.begin_object();
      w.write_string("path", source);
      w.end_object();
      w.write_uint("line", static_cast<std::uint32_t>(
                               ar.currentline > 0 ? ar.currentline : 0));
      w.write_uint("column", 0U);
      w.end_object();
      ++depth;
    }
  }

  w.end_array();
  w.end_object();
  w.end_object();
  send_json_writer(w);
}

/// Refuses a request with a failure response carrying the reason; the
/// session stays usable for the next request.
void send_error_response(int requestSeq, const char *command,
                         const char *message) noexcept {
  core::JsonWriter w;
  write_response_header(w, requestSeq, command, false);
  w.write_string("message", message);
  w.end_object();
  send_json_writer(w);
}

// Three scopes are exposed per frame — Locals, Upvalues, Globals — and
// variablesReference encodes (frameId * 3 + scopeType + 1) so
// handle_variables can decode both from one integer. Both identifiers are
// client-supplied protocol values and stay unsigned until they have been
// checked: the encoding must fit the 32-bit reference and the frame must
// exist on the paused stack, otherwise the request is refused rather than
// narrowed into signed arithmetic that a large id would overflow.
constexpr std::uint32_t kScopesPerFrame = 3U;
constexpr std::uint32_t kMaxFrameId =
    (UINT32_MAX - kScopesPerFrame) / kScopesPerFrame;

/// True when frameId names a level of the paused thread's stack; the
/// range check precedes the int narrowing lua_getstack requires.
bool frame_exists(lua_State *L, std::uint32_t frameId) noexcept {
  if ((L == nullptr) || (frameId > kMaxFrameId)) {
    return false;
  }
  lua_Debug ar{};
  return lua_getstack(L, static_cast<int>(frameId), &ar) != 0;
}

void handle_scopes(int requestSeq, std::uint32_t frameId,
                   lua_State *L) noexcept {
  if (!frame_exists(L, frameId)) {
    send_error_response(requestSeq, "scopes",
                        "frameId does not name a frame of the paused thread");
    return;
  }

  core::JsonWriter w;
  write_response_header(w, requestSeq, "scopes", true);
  w.write_key("body");
  w.begin_object();
  w.begin_array("scopes");

  const std::uint32_t base = frameId * kScopesPerFrame;
  w.begin_object();
  w.write_string("name", "Locals");
  w.write_uint("variablesReference", base + 1U);
  w.write_bool("expensive", false);
  w.end_object();

  w.begin_object();
  w.write_string("name", "Upvalues");
  w.write_uint("variablesReference", base + 2U);
  w.write_bool("expensive", false);
  w.end_object();

  w.begin_object();
  w.write_string("name", "Globals");
  w.write_uint("variablesReference", base + 3U);
  w.write_bool("expensive", true);
  w.end_object();

  w.end_array();
  w.end_object();
  w.end_object();
  send_json_writer(w);
}

// Write a single Lua stack value as a DAP variable value string.
void format_lua_value(lua_State *L, int index, char *buf,
                      std::size_t bufSize) noexcept {
  const int t = lua_type(L, index);
  switch (t) {
  case LUA_TNUMBER:
    if (lua_isinteger(L, index)) {
      std::snprintf(buf, bufSize, "%lld",
                    static_cast<long long>(lua_tointeger(L, index)));
    } else {
      std::snprintf(buf, bufSize, "%g",
                    static_cast<double>(lua_tonumber(L, index)));
    }
    break;
  case LUA_TBOOLEAN:
    std::snprintf(buf, bufSize, "%s",
                  lua_toboolean(L, index) ? "true" : "false");
    break;
  case LUA_TSTRING: {
    const char *s = lua_tostring(L, index);
    std::snprintf(buf, bufSize, "\"%s\"", s != nullptr ? s : "");
  } break;
  case LUA_TNIL:
    std::snprintf(buf, bufSize, "nil");
    break;
  case LUA_TTABLE:
    std::snprintf(buf, bufSize, "table: %p",
                  static_cast<const void *>(lua_topointer(L, index)));
    break;
  case LUA_TFUNCTION:
    std::snprintf(buf, bufSize, "function: %p",
                  static_cast<const void *>(lua_topointer(L, index)));
    break;
  default:
    std::snprintf(buf, bufSize, "%s", lua_typename(L, t));
    break;
  }
}

// Decodes handle_scopes' variablesReference back into frame and scope
// (0 = locals, 1 = upvalues, 2 = globals) and lists that scope. Zero is
// DAP's "no children" sentinel and never a scope, and a reference whose
// frame is not on the paused stack is refused, so the decode below never
// runs on a value handle_scopes could not have issued.
void handle_variables(int requestSeq, std::uint32_t varRef,
                      lua_State *L) noexcept {
  if (varRef == 0U) {
    send_error_response(requestSeq, "variables",
                        "variablesReference must be nonzero");
    return;
  }
  const std::uint32_t encoded = varRef - 1U;
  const std::uint32_t frameIdValue = encoded / kScopesPerFrame;
  const std::uint32_t scopeType = encoded % kScopesPerFrame;
  // Also rejects a null L: frame_exists needs a paused thread to walk.
  if (!frame_exists(L, frameIdValue)) {
    send_error_response(
        requestSeq, "variables",
        "variablesReference does not name a scope of the paused thread");
    return;
  }
  // Bounded by kMaxFrameId through frame_exists, so the narrowing is exact.
  const int frameId = static_cast<int>(frameIdValue);

  core::JsonWriter w;
  write_response_header(w, requestSeq, "variables", true);
  w.write_key("body");
  w.begin_object();
  w.begin_array("variables");

  {
    lua_Debug ar{};
    if (scopeType == 0U && lua_getstack(L, frameId, &ar) != 0) {
      for (int n = 1;; ++n) {
        const char *name = lua_getlocal(L, &ar, n);
        if (name == nullptr) {
          break;
        }
        if (name[0] == '(') {
          lua_pop(L, 1);
          continue;
        }
        char valueBuf[256]{};
        format_lua_value(L, -1, valueBuf, sizeof(valueBuf));
        w.begin_object();
        w.write_string("name", name);
        w.write_string("value", valueBuf);
        w.write_string("type", luaL_typename(L, -1));
        w.write_uint("variablesReference", 0U);
        w.end_object();
        lua_pop(L, 1);
      }
    } else if (scopeType == 1U && lua_getstack(L, frameId, &ar) != 0) {
      lua_getinfo(L, "f", &ar);
      if (lua_isfunction(L, -1)) {
        for (int n = 1;; ++n) {
          const char *name = lua_getupvalue(L, -1, n);
          if (name == nullptr) {
            break;
          }
          char valueBuf[256]{};
          format_lua_value(L, -1, valueBuf, sizeof(valueBuf));
          w.begin_object();
          w.write_string("name", name);
          w.write_string("value", valueBuf);
          w.write_string("type", luaL_typename(L, -1));
          w.write_uint("variablesReference", 0U);
          w.end_object();
          lua_pop(L, 1);
        }
      }
      lua_pop(L, 1); // pop the function
    } else if (scopeType == 2U) {
      lua_pushglobaltable(L);
      lua_pushnil(L);
      int count = 0;
      while (lua_next(L, -2) != 0) {
        if (count >= 50) {
          lua_pop(L, 2);
          break;
        }
        if (lua_type(L, -2) == LUA_TSTRING) {
          const char *name = lua_tostring(L, -2);
            if (name != nullptr && name[0] != '_') {
            char valueBuf[256]{};
            format_lua_value(L, -1, valueBuf, sizeof(valueBuf));
            w.begin_object();
            w.write_string("name", name);
            w.write_string("value", valueBuf);
            w.write_string("type", luaL_typename(L, -1));
            w.write_uint("variablesReference", 0U);
            w.end_object();
            ++count;
          }
        }
        lua_pop(L, 1); // pop value, keep key
      }
      lua_pop(L, 1); // pop globals table
    }
  }

  w.end_array();
  w.end_object();
  w.end_object();
  send_json_writer(w);
}

void handle_evaluate(int requestSeq, lua_State *L,
                     const core::JsonParser &parser,
                     const core::JsonValue &args) noexcept {
  const core::JsonValue *exprVal = parser.get_object_field(args, "expression");
  const char *exprStr = nullptr;
  std::size_t exprLen = 0U;
  if (exprVal != nullptr) {
    parser.as_string(*exprVal, &exprStr, &exprLen);
  }

  char expr[512]{};
  if (exprStr != nullptr && exprLen > 0U) {
    const std::size_t copyLen =
        exprLen < sizeof(expr) - 1U ? exprLen : sizeof(expr) - 1U;
    std::memcpy(expr, exprStr, copyLen);
  }

  char resultBuf[512] = "nil";
  const char *typeName = "nil";

  if (L != nullptr && expr[0] != '\0') {
    char chunk[600]{};
    std::snprintf(chunk, sizeof(chunk), "return (%s)", expr);

    // The expression runs under its own instruction budget on a thread
    // with no debugger hooks (see run_bounded_debug_chunk), so it can
    // neither hold the paused main thread nor re-enter the breakpoint
    // machinery; the paused thread's hooks stay as they are.
    const int status = run_bounded_debug_chunk(L, chunk);
    if (status == LUA_OK) {
      format_lua_value(L, -1, resultBuf, sizeof(resultBuf));
      typeName = luaL_typename(L, -1);
    } else if (status == LUA_ERRSYNTAX) {
      std::snprintf(resultBuf, sizeof(resultBuf), "<parse error>");
      typeName = "error";
    } else {
      const char *err = lua_tostring(L, -1);
      std::snprintf(resultBuf, sizeof(resultBuf), "<error: %s>",
                    err != nullptr ? err : "?");
      typeName = "error";
    }
    lua_pop(L, 1);
  }

  core::JsonWriter w;
  write_response_header(w, requestSeq, "evaluate", true);
  w.write_key("body");
  w.begin_object();
  w.write_string("result", resultBuf);
  w.write_string("type", typeName);
  w.write_uint("variablesReference", 0U);
  w.end_object();
  w.end_object();
  send_json_writer(w);
}

void handle_disconnect(int requestSeq) noexcept {
  core::JsonWriter w;
  write_response_header(w, requestSeq, "disconnect", true);
  w.end_object();
  send_json_writer(w);

  close_dap_client(dap_server_state());
}

// Process a single DAP message. Returns the step mode if a continue/step
// command was received, or Continue with *outResume=false for other commands.
DebugStepMode process_message(const char *body, std::size_t bodyLen,
                              lua_State *L, bool *outResume) noexcept {
  *outResume = false;

  core::JsonParser parser;
  if (!parser.parse(body, bodyLen)) {
    return DebugStepMode::Continue;
  }
  const core::JsonValue *root = parser.root();
  if (root == nullptr) {
    return DebugStepMode::Continue;
  }

  const core::JsonValue *cmdVal = parser.get_object_field(*root, "command");
  std::unique_ptr<char[]> commandStorage{};
  const char *cmdStr = nullptr;
  std::size_t cmdLen = 0U;
  if ((cmdVal == nullptr) ||
      !parser.as_string(*cmdVal, &cmdStr, &cmdLen) || (cmdLen == 0U)) {
    return DebugStepMode::Continue;
  }

  commandStorage.reset(new (std::nothrow) char[cmdLen + 1U]);
  if ((commandStorage == nullptr) ||
      !parser.copy_string(*cmdVal, commandStorage.get(), cmdLen + 1U)) {
    return DebugStepMode::Continue;
  }
  cmdStr = commandStorage.get();

  const core::JsonValue *seqVal = parser.get_object_field(*root, "seq");
  std::uint32_t seq = 0U;
  if (seqVal != nullptr) {
    parser.as_uint(*seqVal, &seq);
  }
  const int requestSeq = static_cast<int>(seq);

  core::JsonValue argsStorage{};
  const core::JsonValue *argsVal = parser.get_object_field(*root, "arguments");
  if (argsVal != nullptr) {
    argsStorage = *argsVal;
  }

  auto cmd_eq = [&](const char *expected) -> bool {
    return std::strcmp(cmdStr, expected) == 0;
  };

  if (cmd_eq("initialize")) {
    handle_initialize(requestSeq);
  } else if (cmd_eq("launch") || cmd_eq("attach")) {
    handle_launch(requestSeq);
  } else if (cmd_eq("configurationDone")) {
    handle_configuration_done(requestSeq);
  } else if (cmd_eq("setBreakpoints")) {
    handle_set_breakpoints(requestSeq, parser, argsStorage);
  } else if (cmd_eq("threads")) {
    handle_threads(requestSeq);
  } else if (cmd_eq("stackTrace")) {
    handle_stack_trace(requestSeq, L);
  } else if (cmd_eq("scopes")) {
    std::uint32_t frameId = 0U;
    if (argsVal != nullptr) {
      const core::JsonValue *fid = parser.get_object_field(*argsVal, "frameId");
      if (fid != nullptr) {
        parser.as_uint(*fid, &frameId);
      }
    }
    handle_scopes(requestSeq, frameId, L);
  } else if (cmd_eq("variables")) {
    std::uint32_t varRef = 0U;
    if (argsVal != nullptr) {
      const core::JsonValue *vr =
          parser.get_object_field(*argsVal, "variablesReference");
      if (vr != nullptr) {
        parser.as_uint(*vr, &varRef);
      }
    }
    handle_variables(requestSeq, varRef, L);
  } else if (cmd_eq("evaluate")) {
    handle_evaluate(requestSeq, L, parser, argsStorage);
  } else if (cmd_eq("continue")) {
    core::JsonWriter w;
    write_response_header(w, requestSeq, "continue", true);
    w.write_key("body");
    w.begin_object();
    w.write_bool("allThreadsContinued", true);
    w.end_object();
    w.end_object();
    send_json_writer(w);
    *outResume = true;
    return DebugStepMode::Continue;
  } else if (cmd_eq("next")) {
    core::JsonWriter w;
    write_response_header(w, requestSeq, "next", true);
    w.end_object();
    send_json_writer(w);
    *outResume = true;
    return DebugStepMode::Next;
  } else if (cmd_eq("stepIn")) {
    core::JsonWriter w;
    write_response_header(w, requestSeq, "stepIn", true);
    w.end_object();
    send_json_writer(w);
    *outResume = true;
    return DebugStepMode::StepIn;
  } else if (cmd_eq("stepOut")) {
    core::JsonWriter w;
    write_response_header(w, requestSeq, "stepOut", true);
    w.end_object();
    send_json_writer(w);
    *outResume = true;
    return DebugStepMode::StepOut;
  } else if (cmd_eq("disconnect")) {
    handle_disconnect(requestSeq);
    *outResume = true;
    return DebugStepMode::Continue;
  } else {
    send_error_response(requestSeq, cmdStr, "unsupported command");
  }

  return DebugStepMode::Continue;
}

} // namespace

// ---------- Public API ----------

/// Reports a stop to the attached client and blocks until it resumes;
/// the debug hook reaches it through the stop handler dap_start installs.
DebugStepMode dap_on_stopped(lua_State *L, const char *source, int line,
                             const char *reason) noexcept;

bool dap_start(std::uint16_t port) noexcept {
  DapServerState &state = dap_server_state();
  if (state.listenSocket != kBadSocket) {
    return true;
  }
  reset_dap_server_state(state);
  if (!platform_init_sockets()) {
    core::log_message(core::LogLevel::Error, "dap",
                      "failed to initialize sockets");
    return false;
  }

  state.listenSocket = socket(AF_INET, SOCK_STREAM, IPPROTO_TCP);
  if (state.listenSocket == kBadSocket) {
    core::log_message(core::LogLevel::Error, "dap",
                      "failed to create listen socket");
    reset_dap_server_state(state);
    platform_shutdown_sockets();
    return false;
  }

  int optVal = 1;
  setsockopt(state.listenSocket, SOL_SOCKET, SO_REUSEADDR,
             reinterpret_cast<const char *>(&optVal),
             static_cast<int>(sizeof(optVal)));

  struct sockaddr_in addr{};
  addr.sin_family = AF_INET;
  addr.sin_addr.s_addr = htonl(INADDR_LOOPBACK);
  addr.sin_port = htons(port);

  if (bind(state.listenSocket, reinterpret_cast<struct sockaddr *>(&addr),
           sizeof(addr)) != 0) {
    core::log_message(core::LogLevel::Error, "dap",
                      "failed to bind listen socket");
    reset_dap_server_state(state);
    platform_shutdown_sockets();
    return false;
  }

  if (listen(state.listenSocket, 1) != 0) {
    core::log_message(core::LogLevel::Error, "dap",
                      "failed to listen on socket");
    reset_dap_server_state(state);
    platform_shutdown_sockets();
    return false;
  }

  if (!platform_set_nonblocking(state.listenSocket)) {
    core::log_message(core::LogLevel::Error, "dap",
                      "failed to set non-blocking");
    reset_dap_server_state(state);
    platform_shutdown_sockets();
    return false;
  }

  char msg[64]{};
  std::snprintf(msg, sizeof(msg), "DAP server listening on port %u",
                static_cast<unsigned>(port));
  core::log_message(core::LogLevel::Info, "dap", msg);
  DebugStopHandler handler{};
  handler.active = &dap_has_client;
  handler.onStopped = &dap_on_stopped;
  set_debug_stop_handler(handler);
  return true;
}

void dap_stop() noexcept {
  set_debug_stop_handler(DebugStopHandler{});
  reset_dap_server_state(dap_server_state());
  platform_shutdown_sockets();
}

bool dap_is_running() noexcept {
  return dap_server_state().listenSocket != kBadSocket;
}

bool dap_has_client() noexcept {
  return dap_server_state().clientSocket != kBadSocket;
}

void dap_inject_would_block(int count) noexcept {
  g_injectedWouldBlocks = (count > 0) ? count : 0;
}

void dap_poll() noexcept {
  DapServerState &state = dap_server_state();
  if (state.listenSocket == kBadSocket) {
    return;
  }
  if (state.clientSocket == kBadSocket) {
    state.clientSocket = accept(state.listenSocket, nullptr, nullptr);
    if (state.clientSocket != kBadSocket) {
      core::log_message(core::LogLevel::Info, "dap", "DAP client connected");
      reset_recv_buffer(state);
      // Client socket stays blocking for the message processing loop.
    }
  }
  if (state.clientSocket != kBadSocket) {
    platform_set_nonblocking(state.clientSocket);
    recv_into_buffer();
    // Every complete frame in the buffer is answered this poll, so a
    // handshake (initialize, setBreakpoints, configurationDone) does not
    // need one engine frame per message. Bounded so a client that
    // floods requests cannot hold the frame.
    constexpr int kMaxMessagesPerPoll = 64;
    for (int handled = 0; handled < kMaxMessagesPerPoll; ++handled) {
      if (state.clientSocket == kBadSocket) {
        break;
      }
      const char *body = nullptr;
      std::size_t bodyLen = 0U;
      std::size_t consumed = 0U;
      const DapMessageExtractResult extractResult =
          try_extract_message(&body, &bodyLen, &consumed);
      if (extractResult == DapMessageExtractResult::Complete) {
        bool resume = false;
        process_message(body, bodyLen, nullptr, &resume);
        consume_recv_buffer(consumed);
        continue;
      }
      if (extractResult == DapMessageExtractResult::Invalid) {
        close_dap_client(state);
      }
      break;
    }
  }
}

DebugStepMode dap_on_stopped(lua_State *L, const char * /*source*/,
                             int /*line*/, const char *reason) noexcept {
  DapServerState &state = dap_server_state();
  if (state.clientSocket == kBadSocket) {
    return DebugStepMode::Continue;
  }

  core::JsonWriter ev;
  write_event_header(ev, "stopped");
  ev.write_key("body");
  ev.begin_object();
  ev.write_string("reason", reason != nullptr ? reason : "breakpoint");
  ev.write_uint("threadId", 1U);
  ev.write_bool("allThreadsStopped", true);
  ev.end_object();
  ev.end_object();
  send_json_writer(ev);

  platform_set_blocking(state.clientSocket);

  DebugStepMode mode = DebugStepMode::Continue;
  for (;;) {
      const char *body = nullptr;
    std::size_t bodyLen = 0U;
    std::size_t consumed = 0U;
    const DapMessageExtractResult extractResult =
        try_extract_message(&body, &bodyLen, &consumed);
    if (extractResult == DapMessageExtractResult::Complete) {
      bool resume = false;
      mode = process_message(body, bodyLen, L, &resume);
      consume_recv_buffer(consumed);
      if (resume) {
        break;
      }
      continue;
    }

    if (extractResult == DapMessageExtractResult::Invalid) {
      close_dap_client(state);
      break;
    }

    if (!recv_into_buffer()) {
      close_dap_client(state);
      break;
    }
  }

  return mode;
}

} // namespace engine::scripting
