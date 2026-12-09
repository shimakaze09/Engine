// The engine's Model Context Protocol (MCP) server (decision 0027). An
// agent harness lists the console registry's described commands as tools
// and calls them; each call runs on the main thread between frames, one at
// a time. No system learns about MCP: a system registers a console command
// with its spec, and the server offers it. Messages are JSON-RPC 2.0, one
// per line, as the MCP stdio transport defines it, over standard input and
// output or a loopback port that the engine_mcp relay forwards a harness's
// standard input and output to.

#pragma once

#include <cstddef>
#include <cstdint>

namespace engine::core {

class JsonWriter;

/// The MCP protocol revision this server speaks; an initialize naming
/// another revision is answered with this one, as the protocol's version
/// negotiation says.
inline constexpr const char *kMcpProtocolVersion = "2025-06-18";

/// Longest message the transports and the relay accept, in bytes, line end
/// excluded. A longer line is answered with a JSON-RPC parse error and
/// dropped.
inline constexpr std::size_t kMaxMcpMessageBytes = 64U * 1024U;

/// Bytes read from one side of an MCP connection and not yet taken: whole
/// newline-delimited messages, then a partial one. Every transport and the
/// engine_mcp relay frame messages through this one buffer, so a line that
/// is too long, a CRLF line end and a peer that never sends a newline are
/// handled the same way everywhere. Read into `bytes + used`, up to
/// `sizeof(bytes) - used`, then call mcp_lines_front.
struct McpLines final {
  char bytes[kMaxMcpMessageBytes * 2U] = {};
  std::size_t used = 0U;
  /// Dropping the rest of a line longer than kMaxMcpMessageBytes.
  bool discarding = false;
  /// Bytes mcp_lines_pop removes: the front message and its line end.
  std::size_t front = 0U;
};

/// What is at the front of an McpLines.
enum class McpLine : std::uint8_t {
  None,     ///< No whole message yet; read more.
  Message,  ///< A message, possibly empty, at `*text` for `*length` bytes.
  Oversized ///< A line over kMaxMcpMessageBytes, reported once.
};

/// Looks at the first message in `lines`. A Message's text excludes its
/// CR and LF and stays valid until mcp_lines_pop. An over-long line is
/// reported once as Oversized; the rest of it is dropped as it arrives,
/// so the buffer never fills with no message to take. After Message or
/// Oversized, call mcp_lines_pop before looking again. Cannot fail and
/// never allocates.
McpLine mcp_lines_front(McpLines &lines, const char **text,
                        std::size_t *length) noexcept;

/// Removes what mcp_lines_front last returned; does nothing after None.
void mcp_lines_pop(McpLines &lines) noexcept;

/// What answering one message produced.
enum class McpReply : std::uint8_t {
  Response, ///< `out` holds the response object to send.
  None,     ///< A notification: nothing is sent.
};

/// Answers one JSON-RPC 2.0 message of `length` bytes against the console
/// registry, writing the response object to `out` (reset first).
/// - `initialize`, `ping` and `tools/list` are answered.
/// - `tools/call` runs the command and returns its output as text content,
///   and its typed result as `structuredContent` with `isError` when it
///   failed.
/// - Notifications (`notifications/initialized` and others) get no reply.
/// - Malformed JSON, an unknown method and bad parameters get JSON-RPC
///   errors.
/// Only commands with a complete spec (console_spec_is_complete) are tools.
/// Main thread only: it runs console commands. Never fails silently: every
/// request gets a response or an error.
McpReply mcp_handle_message(const char *message, std::size_t length,
                            JsonWriter &out) noexcept;

/// Sets stdout aside for the protocol (platform_claim_stdout), so nothing
/// else written to stdout from here on -- a library's debug output, say --
/// can land between two responses: it goes to stderr. Call it first thing
/// in a process that will serve MCP, before bootstrap. False when stdout
/// cannot be set aside; the server then writes to stdout as it is.
bool mcp_stdio_claim_stdout() noexcept;

/// Starts serving MCP over standard input and output. Log lines move to
/// stderr (log_set_console_stream), since stdout now carries the protocol.
/// False when it is already serving. Main thread.
bool mcp_stdio_start() noexcept;

/// True while mcp_stdio_start's server runs.
bool mcp_stdio_active() noexcept;

/// Reads what standard input holds and answers at most one complete
/// message, so commands run between frames one at a time. Once standard
/// input closes and every message has been answered, it asks the platform
/// loop to quit (request_platform_quit): the harness has gone. A no-op
/// unless serving. Main thread, once per frame.
void mcp_stdio_pump() noexcept;

/// Asks whether the engine is still carrying out the last call, so the
/// next must wait. True holds every later message unanswered.
using McpHoldFn = bool (*)(void *user) noexcept;

/// Sets the one hold check mcp_stdio_pump asks before answering a message,
/// or clears it with null. A command whose work spans frames -- step runs
/// one fixed step a frame -- returns at once and holds the next call until
/// the work is done, so every call sees the state the calls before it
/// left. Main thread.
void mcp_set_hold(McpHoldFn fn, void *user) noexcept;

/// Serves MCP on 127.0.0.1:`port` (a free port the OS picks when 0) to one
/// client at a time while the engine runs, as Unreal's editor answers
/// over local HTTP: how a relay reaches an editor or player already open.
/// A client that leaves ends its connection, never the run. Listens on
/// loopback only, so no other machine can reach it. False when already
/// serving or the port cannot be bound (logged). Main thread.
bool mcp_socket_start(std::uint16_t port) noexcept;
/// The port mcp_socket_start bound; 0 when not serving.
std::uint16_t mcp_socket_port() noexcept;

/// The file a serving engine names its port in, so a relay finds the
/// engine without being told: `mcp-port` in the per-user data directory
/// (platform_get_save_dir), holding the port in decimal and a newline.
/// mcp_socket_start writes it and mcp_socket_stop removes it; with several
/// engines serving, the last one started is the one named. False when
/// there is no per-user directory or the path does not fit.
bool mcp_port_file_path(char *out, std::size_t capacity) noexcept;

/// Reads the port a serving engine named in its port file; false when
/// there is no file or it holds no port. The engine may have gone since:
/// a relay still has to connect to know.
bool read_mcp_port_file(std::uint16_t *outPort) noexcept;
/// Accepts a waiting client when none is connected, reads what it sent
/// and answers at most one message, as mcp_stdio_pump does. Main thread.
void mcp_socket_pump() noexcept;
/// Stops serving on the socket and drops its client. Main thread.
void mcp_socket_stop() noexcept;

/// Pumps every transport that is serving, stdio and socket, once: what
/// the run loop calls between frames. Main thread.
void mcp_pump() noexcept;

/// Stops serving and puts log lines back on the stream they were printed
/// to before mcp_stdio_start. Main thread.
void mcp_stdio_stop() noexcept;

} // namespace engine::core
