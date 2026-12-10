// The engine's log: text lines and structured diagnostic records, written
// to the terminal and the log file and handed to registered sinks. The
// levels and channels a line carries are engine/core/log_level.h; the
// record's shape is engine/core/diagnostic.h.

#pragma once

#include "engine/core/diagnostic.h"
#include "engine/core/log_level.h"

#include <cstddef>
#include <cstdint>

namespace engine::core {

/// How log lines are written to stdout and to the log file. Sinks receive
/// the same fields whichever format is set.
enum class LogFormat : std::uint8_t {
  /// `[time][level][channel] message`, for people reading a terminal.
  Text,
  /// One JSON object per line, for agents and CI steps that parse a run's
  /// log:
  /// `{"time":"hh:mm:ss.mmm","level":...,"channel":...,"message":...,`
  /// `"frame":N,"thread":N}`. The time is local wall-clock time, as in Text.
  /// `channel` and `message` are escaped with json_escape, so a message
  /// with quotes, newlines or control characters stays on one line.
  Json,
};

/// Sets the format of every line written after this call. Safe from any
/// thread; shutdown_logging restores Text.
void log_set_format(LogFormat format) noexcept;
/// Where log lines are printed besides the log file.
enum class LogConsoleStream : std::uint8_t {
  Stdout, ///< The default.
  Stderr, ///< While stdout carries a protocol, such as the MCP server's.
};

/// Sets the stream every later line is printed to. Safe from any thread;
/// shutdown_logging restores Stdout.
void log_set_console_stream(LogConsoleStream stream) noexcept;
/// The stream lines are printed to now (Stdout until set).
LogConsoleStream log_console_stream() noexcept;

/// The format lines are written in (Text until log_set_format).
LogFormat log_format() noexcept;
/// Reads a format name as ENGINE_LOG_FORMAT spells it: "text" or "json",
/// exactly. False, leaving `out` unchanged, for anything else or null.
bool parse_log_format(const char *text, LogFormat *out) noexcept;

/// Initializes the owning system for logging.
bool initialize_logging() noexcept;
/// Shuts down the owning system for logging, dropping every still-registered
/// sink under the same lifetime barrier log_unregister_sink provides.
void shutdown_logging() noexcept;
/// Writes one log line (level + channel + message) to the sinks.
void log_message(LogLevel level, const char* channel, const char* message) noexcept;

/// Also writes every log line to the file at `path`, as Unity's Editor.log
/// and Godot's godot.log keep one: a windowed build has no console, so
/// this is where a run's messages outlive it. A file already at `path` is
/// first renamed to `previousPath` (replacing an older one), so the last
/// run's log survives this one. The file is flushed on Error and Fatal,
/// like stdout, and closed by log_close_file or shutdown_logging. Other
/// processes may read it while it is open (a viewer tailing the run); a
/// second writer is refused on Windows. False,
/// with nothing opened and a Warning logged, when either path is null,
/// empty or too long, or the file cannot be opened; lines keep reaching
/// stdout and the sinks either way. Opening while a file is open closes
/// that one first.
bool log_open_file(const char *path, const char *previousPath) noexcept;
/// Flushes and closes the log file log_open_file opened; a no-op when
/// none is open.
void log_close_file() noexcept;
/// The path of the log file this process last opened, kept after it is
/// closed so a failed start can still name it; empty when none was ever
/// opened. Never null.
const char *log_file_path() noexcept;
/// Writes one log line under a named channel.
void log_message(LogLevel level, LogChannel channel,
                 const char *message) noexcept;
/// Publishes the simulation frame index active while log_message runs, so
/// sinks can attach best-effort frame context; callers update it once per
/// frame (e.g. EnginePipeline). Never gates or blocks log_message itself.
void log_set_frame_index(std::uint32_t frameIndex) noexcept;
/// Returns the frame index last published by log_set_frame_index (0 before
/// the first frame or when no caller publishes one, e.g. headless tools).
std::uint32_t log_current_frame_index() noexcept;

// ---------------------------------------------------------------------------
// Generic sink registration: lets an editor-safe consumer
// observe every log_message call without a second logging backend. Sinks
// are invoked synchronously and in registration order from whatever thread
// called log_message, including for LogLevel::Fatal (dispatched before the
// process aborts), so implementations must be reentrant-safe, must not call
// log_message themselves, and must do only fixed-size, non-blocking work
// (no heap allocation, no filesystem I/O) — mirrors the no-allocation
// contract already required of the log-ingest hot path.
// NOLINTNEXTLINE(modernize-use-using)
typedef void (*LogSinkFn)(LogLevel level, const char *channel,
                          const char *message, void *userData) noexcept;

/// Registers a sink invoked on every subsequent log_message call. Returns
/// false when the (fn, userData) pair is already registered or the fixed
/// sink table (kMaxLogSinks) is full; never allocates. A slot counts as full
/// until the sink that left it is done being dispatched, so a registration
/// racing another sink's removal can be refused while that removal drains.
bool log_register_sink(LogSinkFn fn, void *userData) noexcept;
/// Unregisters a sink previously accepted by log_register_sink; a no-op if
/// the (fn, userData) pair is not currently registered. Every call that
/// finds the pair returns only once no dispatch is still inside that sink,
/// so its owner may release userData immediately afterwards — a departing
/// pair stays matchable while its removal drains, so a second concurrent
/// remover of the same pair, or one racing shutdown_logging, waits on the
/// same quiescence rather than returning early. A call that finds nothing
/// means the pair was never registered or its removal has already fully
/// drained. Dispatches release their claim on every sink they snapshotted
/// together, so the wait spans one whole dispatch of the table, bounded by
/// the fixed-size non-blocking work sinks owe above.
///
/// Because it waits, the caller must not hold a lock its own sink acquires. A
/// sink may unregister itself from inside its own callback — that returns
/// without waiting on the call running it, and its userData must stay valid
/// until the callback returns — but a callback must not unregister a
/// different sink: two callbacks removing each other's sink each wait on the
/// other's dispatch and neither returns.
void log_unregister_sink(LogSinkFn fn, void *userData) noexcept;

/// Hard cap on simultaneously registered sinks (fixed table, no growth).
constexpr std::size_t kMaxLogSinks = 4U;

/// Emits one record: prints the same text line log_message prints, hands
/// the text to the text sinks and the record, stamped with the frame and
/// thread, to the record sinks. Fatal still aborts after delivery.
void log_diagnostic(const Diagnostic &diagnostic) noexcept;

/// Emits the "<path>: <reason>" line every asset loader logs, with the
/// path also carried in the record.
void log_path_diagnostic(LogLevel level, const char *channel,
                         const char *path, const char *reason) noexcept;
void log_path_diagnostic(LogLevel level, LogChannel channel, const char *path,
                         const char *reason) noexcept;

/// A sink that receives every record log_message or log_diagnostic
/// emits, under the same contract as LogSinkFn (fixed-size, non-blocking
/// work; never log from inside). Shares the sink table and its lifetime
/// barrier with the text sinks.
// NOLINTNEXTLINE(modernize-use-using)
typedef void (*DiagnosticSinkFn)(const Diagnostic &diagnostic,
                                 void *userData) noexcept;

/// Registers a record sink; false when the pair is already registered or
/// the table is full.
bool log_register_diagnostic_sink(DiagnosticSinkFn fn, void *userData) noexcept;
/// Unregisters a record sink with log_unregister_sink's quiescence
/// guarantee.
void log_unregister_diagnostic_sink(DiagnosticSinkFn fn,
                                    void *userData) noexcept;

} // namespace engine::core
