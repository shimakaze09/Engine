// Implements engine_mcp, the relay an agent harness starts as its MCP
// server (decision 0027): with an editor or player serving MCP on a
// loopback port (--mcp-port), named in the per-user port file or given
// with --port, it forwards each message from standard input to that port
// and each response back to standard output, as Unity's MCP relay
// forwards to its editor bridge. With none serving, it runs
// `engine_player --mcp --headless [project]` beside it in its place.
//
// Each call has a time limit (--call-timeout, 120 seconds by default): a
// call the engine has not answered by then gets a JSON-RPC error, and a
// late answer to it is dropped, so a harness never waits on a stuck call.
// The engine runs one call at a time between frames, so the relay, which
// sees every request and response, is where the limit can be kept.

#include "engine/core/command_line.h"
#include "engine/core/json.h"
#include "engine/core/loopback_socket.h"
#include "engine/core/mcp_server.h"
#include "engine/core/platform.h"

#include <array>
#include <chrono>
#include <cstdint>
#include <cstdio>
#include <cstring>

namespace {

using namespace engine::core;
using Clock = std::chrono::steady_clock;

constexpr CommandLineOption kOptions[] = {
    {"port", CommandLineOptionKind::Value},
    {"call-timeout", CommandLineOptionKind::Value},
};

constexpr const char *kUsage =
    "Usage: engine_mcp [--port <port>] [--call-timeout <seconds>] "
    "[<project for a headless player>]";

/// How long connecting to a named port may take: a loopback connect
/// completes at once or is refused, so this only bounds a wedged peer.
constexpr std::uint32_t kConnectMs = 2000U;
/// How long the relay idles waiting for either side before it looks again.
constexpr std::uint32_t kIdleWaitMs = 10U;
/// How long one write to the engine may wait for it to drain.
constexpr std::uint32_t kWriteWaitMs = 5000U;
/// Calls the relay tracks at once; a harness sends one at a time, as MCP
/// clients do over stdio, so this is far beyond any real backlog.
constexpr std::size_t kMaxPending = 64U;

/// A request sent to the engine and not yet answered.
struct Pending final {
  char id[128] = {};
  Clock::time_point sent{};
  bool abandoned = false;
  bool used = false;
};

std::array<Pending, kMaxPending> g_pending{};

McpLines g_fromHarness{};
McpLines g_fromEngine{};

/// The harness's side of the protocol: standard output, claimed in binary
/// so a line ends in \n alone, with anything else printed sent to stderr.
std::FILE *g_protocol = stdout;

bool write_protocol(const char *bytes, std::size_t size) noexcept {
  const bool wrote = std::fwrite(bytes, 1U, size, g_protocol) == size;
  return (std::fflush(g_protocol) == 0) && wrote;
}

/// Sends one message line to the harness.
bool send_message(const char *text, std::size_t length) noexcept {
  return write_protocol(text, length) && write_protocol("\n", 1U);
}

/// The id of a JSON-RPC message as its JSON text (`1`, `"a"`), or false
/// when it has none; `isRequest` says whether it carries a method.
bool message_id(const char *line, std::size_t length, char *id,
                std::size_t capacity, bool *isRequest) noexcept {
  static JsonParser parser;
  if (!parser.parse(line, length) || (parser.root() == nullptr) ||
      (parser.root()->type != JsonValue::Type::Object)) {
    return false;
  }
  JsonValue method{};
  *isRequest = parser.get_object_field(*parser.root(), "method", &method);
  JsonValue value{};
  if (!parser.get_object_field(*parser.root(), "id", &value) ||
      (value.type == JsonValue::Type::Null)) {
    return false;
  }
  const auto size = static_cast<std::size_t>(value.end - value.begin);
  if (size >= capacity) {
    return false;
  }
  std::memcpy(id, value.begin, size);
  id[size] = '\0';
  return true;
}

Pending *find_pending(const char *id) noexcept {
  for (Pending &entry : g_pending) {
    if (entry.used && (std::strcmp(entry.id, id) == 0)) {
      return &entry;
    }
  }
  return nullptr;
}

void track(const char *id) noexcept {
  for (Pending &entry : g_pending) {
    if (!entry.used) {
      entry = Pending{};
      std::snprintf(entry.id, sizeof(entry.id), "%s", id);
      entry.sent = Clock::now();
      entry.used = true;
      return;
    }
  }
  std::fprintf(stderr,
               "engine_mcp: %zu calls are already waiting; call %s has no "
               "time limit\n",
               kMaxPending, id);
}

bool any_waiting() noexcept {
  for (const Pending &entry : g_pending) {
    if (entry.used && !entry.abandoned) {
      return true;
    }
  }
  return false;
}

/// Answers `entry` with a JSON-RPC error on the harness's side and stops
/// waiting for the engine's answer, which is dropped if it comes.
void fail_call(Pending &entry, const char *why) noexcept {
  char line[512] = {};
  const int length = std::snprintf(
      line, sizeof(line),
      "{\"jsonrpc\":\"2.0\",\"id\":%s,\"error\":{\"code\":-32001,"
      "\"message\":\"%s\"}}\n",
      entry.id, why);
  if (length > 0) {
    static_cast<void>(write_protocol(line, static_cast<std::size_t>(length)));
  }
  entry.abandoned = true;
}

/// Forwards every message the harness sent to the engine, tracking
/// requests; false when the engine refused a write. An over-long line is
/// answered here with the parse error the engine would give it.
bool forward_requests(SocketHandle engine) noexcept {
  const char *text = nullptr;
  std::size_t length = 0U;
  for (;;) {
    const McpLine line = mcp_lines_front(g_fromHarness, &text, &length);
    if (line == McpLine::None) {
      return true;
    }
    if (line == McpLine::Oversized) {
      constexpr const char kTooLong[] =
          "{\"jsonrpc\":\"2.0\",\"id\":null,\"error\":{\"code\":-32700,"
          "\"message\":\"The message is longer than the engine accepts\"}}";
      static_cast<void>(send_message(kTooLong, sizeof(kTooLong) - 1U));
    } else if (length > 0U) {
      char id[128] = {};
      bool isRequest = false;
      if (message_id(text, length, id, sizeof(id), &isRequest) && isRequest) {
        track(id);
      }
      if (!loopback_write(engine, text, length, kWriteWaitMs) ||
          !loopback_write(engine, "\n", 1U, kWriteWaitMs)) {
        return false;
      }
    }
    mcp_lines_pop(g_fromHarness);
  }
}

/// Forwards every response from the engine to the harness, dropping
/// answers to calls that already timed out.
void forward_responses() noexcept {
  const char *text = nullptr;
  std::size_t length = 0U;
  for (;;) {
    const McpLine line = mcp_lines_front(g_fromEngine, &text, &length);
    if (line == McpLine::None) {
      return;
    }
    if (line == McpLine::Oversized) {
      std::fprintf(stderr, "engine_mcp: dropped an over-long line from the "
                           "engine\n");
    } else if (length > 0U) {
      char id[128] = {};
      bool isRequest = false;
      Pending *entry = message_id(text, length, id, sizeof(id), &isRequest)
                           ? find_pending(id)
                           : nullptr;
      const bool late = (entry != nullptr) && entry->abandoned;
      if (entry != nullptr) {
        entry->used = false;
      }
      if (!late) {
        static_cast<void>(send_message(text, length));
      }
    }
    mcp_lines_pop(g_fromEngine);
  }
}

/// Relays between the harness and the engine on `engine` until the harness
/// closes its input and every call is answered or timed out (0), or the
/// engine goes away (1).
int relay(SocketHandle engine, std::uint32_t callTimeoutSeconds) noexcept {
  bool harnessOpen = true;
  for (;;) {
    while (harnessOpen && (g_fromHarness.used < sizeof(g_fromHarness.bytes))) {
      std::size_t got = 0U;
      const StdinRead read = platform_read_stdin(
          g_fromHarness.bytes + g_fromHarness.used,
          sizeof(g_fromHarness.bytes) - g_fromHarness.used, &got);
      g_fromHarness.used += got;
      if (read == StdinRead::Closed) {
        harnessOpen = false;
        // A last message with no newline is still a message, as the
        // engine's own transports treat it.
        if ((g_fromHarness.used > 0U) &&
            (g_fromHarness.used < sizeof(g_fromHarness.bytes))) {
          g_fromHarness.bytes[g_fromHarness.used++] = '\n';
        }
      } else if (read == StdinRead::Empty) {
        break;
      }
    }
    if (!forward_requests(engine)) {
      std::fprintf(stderr, "engine_mcp: the engine stopped reading\n");
      return 1;
    }
    bool engineOpen = true;
    if (loopback_wait_readable(engine, kIdleWaitMs)) {
      std::size_t got = 0U;
      const SocketRead read = loopback_read(
          engine, g_fromEngine.bytes + g_fromEngine.used,
          sizeof(g_fromEngine.bytes) - g_fromEngine.used, &got);
      engineOpen = (read != SocketRead::Closed);
      g_fromEngine.used += got;
    }
    forward_responses();
    const Clock::time_point now = Clock::now();
    for (Pending &entry : g_pending) {
      if (entry.used && !entry.abandoned &&
          (now - entry.sent >= std::chrono::seconds(callTimeoutSeconds))) {
        char why[160] = {};
        std::snprintf(why, sizeof(why),
                      "the engine did not answer within the %u-second call "
                      "time limit (--call-timeout); its answer, if it "
                      "comes, is dropped",
                      static_cast<unsigned>(callTimeoutSeconds));
        fail_call(entry, why);
      }
    }
    if (!engineOpen) {
      for (Pending &entry : g_pending) {
        if (entry.used && !entry.abandoned) {
          fail_call(entry, "the engine went away before it answered");
        }
      }
      std::fprintf(stderr, "engine_mcp: the engine closed the connection\n");
      return 1;
    }
    if (!harnessOpen && !any_waiting() && (g_fromHarness.used == 0U)) {
      return 0;
    }
  }
}

/// Runs a headless player beside this executable in the relay's place,
/// serving MCP on this process's standard input and output.
int run_headless_player(const char *project) noexcept {
  char appDir[512] = {};
  if (!platform_get_app_dir(appDir, sizeof(appDir))) {
    std::fprintf(stderr, "engine_mcp: cannot find its own directory\n");
    return 1;
  }
  const std::size_t length = std::strlen(appDir);
  const char *separator = ((length > 0U) && ((appDir[length - 1U] == '/') ||
                                             (appDir[length - 1U] == '\\')))
                              ? ""
                              : "/";
  char player[640] = {};
#if defined(_WIN32)
  std::snprintf(player, sizeof(player), "%s%sengine_player.exe", appDir,
                separator);
#elif defined(__APPLE__)
  std::snprintf(player, sizeof(player),
                "%s%sengine_player.app/Contents/MacOS/engine_player", appDir,
                separator);
#else
  std::snprintf(player, sizeof(player), "%s%sengine_player", appDir,
                separator);
#endif
  const char *argv[] = {player, "--mcp", "--headless", project, nullptr};
  if (project == nullptr) {
    argv[3] = nullptr;
  }
  const int code = platform_run_in_place(player, argv);
  if (code < 0) {
    std::fprintf(stderr, "engine_mcp: no engine serves MCP and %s could not "
                         "start\n",
                 player);
    return 1;
  }
  return code;
}

} // namespace

/// Runs the relay.
int main(int argc, char **argv) {
  const auto commandLine = parse_command_line(
      argc, argv, kOptions, sizeof(kOptions) / sizeof(kOptions[0]), 1U);
  std::uint16_t port = 0U;
  std::uint32_t callTimeoutSeconds = 120U;
  const char *bad = nullptr;
  if (!commandLine.has_value()) {
    bad = command_line_failure_text(commandLine.error().kind);
  } else if (commandLine->has("port") &&
             (!parse_port_number(commandLine->value("port"), &port) ||
              (port == 0U))) {
    bad = "--port must be a port from 1 to 65535";
  } else if (commandLine->has("call-timeout") &&
             !parse_frame_count(commandLine->value("call-timeout"),
                                &callTimeoutSeconds)) {
    bad = "--call-timeout must be a positive whole number of seconds";
  }
  if (bad != nullptr) {
    std::fprintf(stderr, "engine_mcp: %s\n\n%s\n", bad, kUsage);
    return 2;
  }
  const char *project = commandLine->positional(0U);

  const bool named = (port != 0U) || read_mcp_port_file(&port);
  const SocketHandle engine =
      named ? loopback_connect(port, kConnectMs) : kNoSocket;
  if (engine == kNoSocket) {
    if (commandLine->has("port")) {
      std::fprintf(stderr, "engine_mcp: nothing serves MCP on port %u\n",
                   static_cast<unsigned>(port));
      return 1;
    }
    return run_headless_player(project);
  }
  std::FILE *protocol = platform_claim_stdout();
  if (protocol != nullptr) {
    g_protocol = protocol;
  }
  std::fprintf(stderr, "engine_mcp: relaying to the engine on port %u\n",
               static_cast<unsigned>(port));
  const int code = relay(engine, callTimeoutSeconds);
  loopback_close(engine);
  return code;
}
