// Implements logging behavior for the Engine core engine: the text line,
// the structured record every line also carries, and the shared sink
// table both kinds of sink live in.

#include "engine/core/logging.h"

#include "engine/core/diagnostic.h"
#include "engine/core/job_system.h"
#include "engine/core/json_escape.h"

#include <array>
#include <atomic>
#include <chrono>
#include <condition_variable>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <ctime>
#include <mutex>

#if defined(_WIN32)
#include <share.h>
#endif

namespace engine::core {

namespace {

std::atomic<bool> g_loggingInitialized{false};
std::atomic<std::uint32_t> g_frameIndex{0U};
std::atomic<LogFormat> g_format{LogFormat::Text};
std::atomic<bool> g_consoleToStderr{false};

/// The stream log lines are printed to: stdout, or stderr while stdout
/// carries a protocol (log_set_console_stream).
std::FILE *console_stream() noexcept {
  return g_consoleToStderr.load(std::memory_order_relaxed) ? stderr : stdout;
}

/// The run's log file (log_open_file). Guarded by g_logFileMutex, which
/// every writer takes for one line, so a line never interleaves another
/// and closing never races a write in progress.
std::mutex g_logFileMutex{};
std::FILE *g_logFile = nullptr;
char g_logFilePath[512] = {};

/// One fixed sink table slot; unused slots have fn == nullptr. A retiring
/// slot keeps its (fn, userData) pair matchable while its removal drains:
/// dispatches skip it, registration treats it as occupied, and any remover
/// that matches it — a second concurrent remover of the same pair, or one
/// racing shutdown's table-wide retire — waits on the same quiescence
/// instead of returning while a dispatch may still be inside the sink.
struct SinkSlot final {
  LogSinkFn fn = nullptr;
  DiagnosticSinkFn recordFn = nullptr;
  void *userData = nullptr;
  bool retiring = false;

  /// True when the slot holds either kind of sink.
  bool occupied() const noexcept {
    return (fn != nullptr) || (recordFn != nullptr);
  }
  /// True when the slot holds exactly this registration.
  bool matches(LogSinkFn textFn, DiagnosticSinkFn diagnosticFn,
               void *data) const noexcept {
    return (fn == textFn) && (recordFn == diagnosticFn) && (userData == data);
  }
};

std::mutex g_sinkMutex{};
std::array<SinkSlot, kMaxLogSinks> g_sinks{};

/// Dispatches that snapshotted each slot and have not finished their walk,
/// guarded by g_sinkMutex. A slot is quiescent at zero, which is the point at
/// which its owner's userData can no longer be reached through a dispatch
/// snapshot; removal waits for that, so unregister doubles as the lifetime
/// barrier.
std::array<std::uint32_t, kMaxLogSinks> g_sinkActive{};

/// Signalled by a dispatch that has finished calling its snapshot, waking the
/// removals waiting for the slots it held.
std::condition_variable g_sinkQuiescent{};

/// The calling thread's own share of g_sinkActive. Quiescence checks subtract
/// it so a sink that removes itself (or the logging system) from inside its
/// own callback is not waiting on the dispatch that is running it.
thread_local std::array<std::uint32_t, kMaxLogSinks> t_sinkActiveOnThread{};

/// True when no dispatch except the calling thread's own can still reach the
/// slot. Only the caller's share is subtracted, so a thread waiting here still
/// waits out every other thread's dispatch of this slot. Callers must hold
/// g_sinkMutex.
bool slot_quiescent_for_caller(std::size_t index) noexcept {
  return g_sinkActive[index] <= t_sinkActiveOnThread[index];
}

/// Blocks until every removed slot is quiescent for the caller, then returns.
/// A dispatch releases its claim on all the slots it snapshotted at once, so
/// this spans a whole dispatch of the table rather than one callback; the sink
/// contract in logging.h — fixed-size, non-blocking work — is what bounds it.
void wait_for_slots_quiescent(std::unique_lock<std::mutex> &lock,
                              std::size_t first, std::size_t last) noexcept {
  g_sinkQuiescent.wait(lock, [first, last]() noexcept {
    for (std::size_t i = first; i < last; ++i) {
      if (!slot_quiescent_for_caller(i)) {
        return false;
      }
    }
    return true;
  });
}

/// Calls every registered sink with the given event. The sink table lock is
/// held only for the fixed-size iteration, never across a sink callback's own
/// external work, keeping this dispatch lock-light; the snapshot the callbacks
/// run from is kept honest by counting each call in g_sinkActive, so a
/// concurrent unregister cannot retire a sink's userData mid-walk.
void dispatch_to_sinks(LogLevel level, const char *channel,
                       const char *message,
                       const Diagnostic &record) noexcept {
  std::array<SinkSlot, kMaxLogSinks> snapshot{};
  {
    std::lock_guard<std::mutex> lock(g_sinkMutex);
    snapshot = g_sinks;
    for (std::size_t i = 0U; i < kMaxLogSinks; ++i) {
      // A retiring slot is no longer dispatched: its removal is already
      // draining, and a new claim here would extend the wait it is
      // draining toward. Blanked in the snapshot so the call loop below
      // cannot pick it up.
      if (snapshot[i].retiring) {
        snapshot[i] = SinkSlot{};
        continue;
      }
      if (snapshot[i].occupied()) {
        ++g_sinkActive[i];
        ++t_sinkActiveOnThread[i];
      }
    }
  }
  for (const SinkSlot &slot : snapshot) {
    if (slot.fn != nullptr) {
      slot.fn(level, channel, message, slot.userData);
    } else if (slot.recordFn != nullptr) {
      slot.recordFn(record, slot.userData);
    }
  }
  {
    std::lock_guard<std::mutex> lock(g_sinkMutex);
    for (std::size_t i = 0U; i < kMaxLogSinks; ++i) {
      if (snapshot[i].occupied()) {
        --g_sinkActive[i];
        --t_sinkActiveOnThread[i];
      }
    }
  }
  // Notified outside the lock; the counts above drop under it, so a waiter
  // holding the lock cannot miss this wakeup.
  g_sinkQuiescent.notify_all();
}

/// The fields of one written line.
struct LineFields final {
  const char *timestamp = "";
  const char *level = "";
  const char *channel = "";
  const char *text = "";
  std::uint32_t frame = 0U;
  std::uint32_t thread = 0U;
};

/// json_escape sink writing to the FILE in `user`.
bool put_to_file(const char *bytes, std::size_t size, void *user) noexcept {
  return std::fwrite(bytes, 1U, size, static_cast<std::FILE *>(user)) == size;
}

/// Holds a stream's lock for one line written in several calls, so a line
/// another thread logs cannot land in the middle of it.
class StreamLock final {
public:
  explicit StreamLock(std::FILE *stream) noexcept : m_stream(stream) {
#if defined(_WIN32)
    _lock_file(m_stream);
#else
    flockfile(m_stream);
#endif
  }
  ~StreamLock() noexcept {
#if defined(_WIN32)
    _unlock_file(m_stream);
#else
    funlockfile(m_stream);
#endif
  }
  StreamLock(const StreamLock &) = delete;
  StreamLock &operator=(const StreamLock &) = delete;

private:
  std::FILE *m_stream;
};

/// Writes one line to `out` in `format`.
void write_line(std::FILE *out, LogFormat format,
                const LineFields &line) noexcept {
  if (format == LogFormat::Text) {
    std::fprintf(out, "[%s][%s][%s] %s\n", line.timestamp, line.level,
                 line.channel, line.text);
    return;
  }
  const StreamLock lock(out);
  std::fprintf(out, "{\"time\":\"%s\",\"level\":\"%s\",\"channel\":\"",
               line.timestamp, line.level);
  static_cast<void>(json_escape(line.channel, &put_to_file, out));
  std::fputs("\",\"message\":\"", out);
  static_cast<void>(json_escape(line.text, &put_to_file, out));
  std::fprintf(out, "\",\"frame\":%u,\"thread\":%u}\n",
               static_cast<unsigned>(line.frame),
               static_cast<unsigned>(line.thread));
}

/// Copies `text` into a fixed field, cutting it to fit.
void copy_field(char *out, std::size_t capacity, const char *text) noexcept {
  if (capacity == 0U) {
    return;
  }
  if (text == nullptr) {
    out[0] = '\0';
    return;
  }
  std::snprintf(out, capacity, "%s", text);
}

/// Prints the text line and delivers it to every sink; `text` is the
/// full message (log_message prints all of it, however long) and
/// `record` carries the structured fields.
void emit(LogLevel level, const char *channel, const char *text,
          Diagnostic record) noexcept {
  if (!g_loggingInitialized.load(std::memory_order_acquire)) {
    return;
  }

  record.frame = g_frameIndex.load(std::memory_order_relaxed);
  record.thread = current_thread_index();

  const auto now = std::chrono::system_clock::now();
  const auto ms = std::chrono::duration_cast<std::chrono::milliseconds>(
      now.time_since_epoch()) % 1000;
  const std::time_t t = std::chrono::system_clock::to_time_t(now);
  std::tm tmInfo{};
#if defined(_WIN32)
  localtime_s(&tmInfo, &t);
#else
  localtime_r(&t, &tmInfo);
#endif
  char timestamp[24] = {};
  std::snprintf(timestamp, sizeof(timestamp), "%02d:%02d:%02d.%03d",
      tmInfo.tm_hour, tmInfo.tm_min, tmInfo.tm_sec,
      static_cast<int>(ms.count()));

  LineFields line{};
  line.timestamp = timestamp;
  line.level = log_level_to_string(level);
  line.channel = channel;
  line.text = text;
  line.frame = record.frame;
  line.thread = record.thread;
  const LogFormat format = g_format.load(std::memory_order_relaxed);
  std::FILE *const console = console_stream();
  write_line(console, format, line);
  {
    std::lock_guard<std::mutex> lock(g_logFileMutex);
    if (g_logFile != nullptr) {
      write_line(g_logFile, format, line);
      if ((level == LogLevel::Error) || (level == LogLevel::Fatal)) {
        std::fflush(g_logFile);
      }
    }
  }

  // Sinks run even for Fatal so an editor-side capture still records the
  // message that is about to abort the process (the Fatal-only-abort
  // contract governs process exit, not diagnostic capture).
  dispatch_to_sinks(level, channel, text, record);

  // Error and Fatal flush. When stdout is a pipe or a file it is fully
  // buffered, so whatever is still in the buffer dies with the process --
  // and the lines immediately before a crash are the ones worth having.
  // Trace, Info and Warning stay buffered: they are the bulk of the
  // output, and flushing each one costs a syscall per line.
  if ((level == LogLevel::Error) || (level == LogLevel::Fatal)) {
    std::fflush(console);
  }
  if (level == LogLevel::Fatal) {
    std::abort();
  }
}

/// Registers one sink of either kind into a free slot.
bool register_slot(LogSinkFn fn, DiagnosticSinkFn recordFn,
                   void *userData) noexcept {
  if ((fn == nullptr) == (recordFn == nullptr)) {
    return false;
  }
  std::lock_guard<std::mutex> lock(g_sinkMutex);
  std::size_t freeIndex = kMaxLogSinks;
  for (std::size_t i = 0U; i < kMaxLogSinks; ++i) {
    if (g_sinks[i].matches(fn, recordFn, userData)) {
      return false;
    }
    if ((freeIndex == kMaxLogSinks) && !g_sinks[i].occupied() &&
        (g_sinkActive[i] == 0U)) {
      freeIndex = i;
    }
  }
  if (freeIndex == kMaxLogSinks) {
    return false;
  }
  g_sinks[freeIndex] = SinkSlot{fn, recordFn, userData, false};
  return true;
}

/// Unregisters one sink of either kind, waiting out any dispatch inside it.
void unregister_slot(LogSinkFn fn, DiagnosticSinkFn recordFn,
                     void *userData) noexcept {
  std::unique_lock<std::mutex> lock(g_sinkMutex);
  for (std::size_t i = 0U; i < kMaxLogSinks; ++i) {
    if (g_sinks[i].matches(fn, recordFn, userData)) {
      g_sinks[i].retiring = true;
      wait_for_slots_quiescent(lock, i, i + 1U);
      if (g_sinks[i].matches(fn, recordFn, userData) && g_sinks[i].retiring) {
        g_sinks[i] = SinkSlot{};
      }
      return;
    }
  }
}

} // namespace

const char *log_level_to_string(LogLevel level) noexcept {
  switch (level) {
  case LogLevel::Trace:
    return "Trace";
  case LogLevel::Info:
    return "Info";
  case LogLevel::Warning:
    return "Warning";
  case LogLevel::Error:
    return "Error";
  case LogLevel::Fatal:
    return "Fatal";
  default:
    return "Unknown";
  }
}

/// Initializes the owning system for logging.
bool initialize_logging() noexcept {
  g_loggingInitialized.store(true, std::memory_order_release);
  return true;
}

void log_set_format(LogFormat format) noexcept {
  g_format.store(format, std::memory_order_relaxed);
}

void log_set_console_stream(LogConsoleStream stream) noexcept {
  g_consoleToStderr.store(stream == LogConsoleStream::Stderr,
                          std::memory_order_relaxed);
}

LogConsoleStream log_console_stream() noexcept {
  return g_consoleToStderr.load(std::memory_order_relaxed)
             ? LogConsoleStream::Stderr
             : LogConsoleStream::Stdout;
}

LogFormat log_format() noexcept {
  return g_format.load(std::memory_order_relaxed);
}

bool parse_log_format(const char *text, LogFormat *out) noexcept {
  if ((text == nullptr) || (out == nullptr)) {
    return false;
  }
  if (std::strcmp(text, "text") == 0) {
    *out = LogFormat::Text;
    return true;
  }
  if (std::strcmp(text, "json") == 0) {
    *out = LogFormat::Json;
    return true;
  }
  return false;
}

/// Shuts down the owning system for logging.
void shutdown_logging() noexcept {
  g_loggingInitialized.store(false, std::memory_order_release);
  g_format.store(LogFormat::Text, std::memory_order_relaxed);
  g_consoleToStderr.store(false, std::memory_order_relaxed);
  log_close_file();
  // Drop any sink its owner failed to unregister so a dead sink is
  // never dispatched to after a later re-initialization. Teardown owes the
  // same lifetime barrier as unregister: it returns only once no dispatch is
  // still inside one of the sinks it just dropped. Slots are retired, not
  // cleared, until the drain completes, so an unregister racing this
  // teardown still matches its pair and waits on the same quiescence
  // instead of finding an already-empty table and returning early.
  std::unique_lock<std::mutex> lock(g_sinkMutex);
  for (std::size_t i = 0U; i < kMaxLogSinks; ++i) {
    if (g_sinks[i].occupied()) {
      g_sinks[i].retiring = true;
    }
  }
  wait_for_slots_quiescent(lock, 0U, kMaxLogSinks);
  g_sinks = {};
}

bool log_open_file(const char *path, const char *previousPath) noexcept {
  const std::size_t pathLength = (path != nullptr) ? std::strlen(path) : 0U;
  const std::size_t previousLength =
      (previousPath != nullptr) ? std::strlen(previousPath) : 0U;
  if ((pathLength == 0U) || (pathLength >= sizeof(g_logFilePath)) ||
      (previousLength == 0U)) {
    log_message(LogLevel::Warning, "core",
                "log file path is empty or too long; logging to the console "
                "only");
    return false;
  }
  log_close_file();
  // The previous run's log is kept, not appended to: one file per run,
  // the last one beside it. A missing file is not an error.
  static_cast<void>(std::remove(previousPath));
  static_cast<void>(std::rename(path, previousPath));
  std::FILE *file = nullptr;
#if defined(_WIN32)
  // fopen_s opens without sharing, so nothing could read the log while the
  // engine runs. _SH_DENYWR lets a viewer or `Get-Content -Wait` read it and
  // keeps a second writer out.
  file = _fsopen(path, "w", _SH_DENYWR);
#else
  file = std::fopen(path, "w");
#endif
  if (file == nullptr) {
    char message[640] = {};
    std::snprintf(message, sizeof(message),
                  "could not open the log file %s; logging to the console "
                  "only",
                  path);
    log_message(LogLevel::Warning, "core", message);
    return false;
  }
  std::lock_guard<std::mutex> lock(g_logFileMutex);
  g_logFile = file;
  std::memcpy(g_logFilePath, path, pathLength + 1U);
  return true;
}

void log_close_file() noexcept {
  std::lock_guard<std::mutex> lock(g_logFileMutex);
  if (g_logFile != nullptr) {
    std::fclose(g_logFile);
    g_logFile = nullptr;
  }
}

const char *log_file_path() noexcept {
  std::lock_guard<std::mutex> lock(g_logFileMutex);
  return g_logFilePath;
}

const char *log_channel_name(LogChannel channel) noexcept {
  switch (channel) {
  case LogChannel::Engine:
    return "engine";
  case LogChannel::Runtime:
    return "runtime";
  case LogChannel::World:
    return "world";
  case LogChannel::Renderer:
    return "renderer";
  case LogChannel::RenderDevice:
    return "render_device";
  case LogChannel::RenderPrep:
    return "render_prep";
  case LogChannel::Shader:
    return "shader";
  case LogChannel::Shadow:
    return "shadow";
  case LogChannel::ShadowMap:
    return "shadow_map";
  case LogChannel::PassResources:
    return "pass_resources";
  case LogChannel::Bgfx:
    return "bgfx";
  case LogChannel::Scripting:
    return "scripting";
  case LogChannel::Dap:
    return "dap";
  case LogChannel::Editor:
    return "editor";
  case LogChannel::Assets:
    return "assets";
  case LogChannel::AssetStreaming:
    return "asset_streaming";
  case LogChannel::Streaming:
    return "streaming";
  case LogChannel::Save:
    return "save";
  case LogChannel::Prefab:
    return "prefab";
  case LogChannel::Audio:
    return "audio";
  case LogChannel::Physics:
    return "physics";
  case LogChannel::Animation:
    return "animation";
  case LogChannel::EntityPool:
    return "entity_pool";
  case LogChannel::Jobs:
    return "jobs";
  case LogChannel::Slice:
    return "slice";
  }
  return "engine";
}

void log_message(LogLevel level, LogChannel channel,
                 const char *message) noexcept {
  log_message(level, log_channel_name(channel), message);
}

void log_message(LogLevel level,
                 const char *channel,
                 const char *message) noexcept {
  emit(level, channel, (message != nullptr) ? message : "",
       make_diagnostic(level, channel, message));
}

Diagnostic make_diagnostic(LogLevel level, const char *channel,
                           const char *message) noexcept {
  Diagnostic record{};
  record.level = level;
  copy_field(record.channel, sizeof(record.channel), channel);
  if (message == nullptr) {
    return record;
  }
  const std::size_t length = std::strlen(message);
  if (length < sizeof(record.message)) {
    std::memcpy(record.message, message, length + 1U);
  } else {
    constexpr char kCut[] = "...";
    const std::size_t keep = sizeof(record.message) - sizeof(kCut);
    std::memcpy(record.message, message, keep);
    std::memcpy(record.message + keep, kCut, sizeof(kCut));
  }
  return record;
}

Diagnostic make_diagnostic(LogLevel level, LogChannel channel,
                           const char *message) noexcept {
  return make_diagnostic(level, log_channel_name(channel), message);
}

void diagnostic_set_path(Diagnostic *diagnostic, const char *path) noexcept {
  if (diagnostic != nullptr) {
    copy_field(diagnostic->path, sizeof(diagnostic->path), path);
  }
}

void log_diagnostic(const Diagnostic &diagnostic) noexcept {
  emit(diagnostic.level, diagnostic.channel, diagnostic.message, diagnostic);
}

void log_path_diagnostic(LogLevel level, const char *channel,
                         const char *path, const char *reason) noexcept {
  char text[Diagnostic::kMaxMessage] = {};
  std::snprintf(text, sizeof(text), "%s: %s",
                (path != nullptr) ? path : "(null)",
                (reason != nullptr) ? reason : "unknown error");
  Diagnostic record = make_diagnostic(level, channel, text);
  diagnostic_set_path(&record, path);
  log_diagnostic(record);
}

void log_path_diagnostic(LogLevel level, LogChannel channel, const char *path,
                         const char *reason) noexcept {
  log_path_diagnostic(level, log_channel_name(channel), path, reason);
}

void log_set_frame_index(std::uint32_t frameIndex) noexcept {
  g_frameIndex.store(frameIndex, std::memory_order_relaxed);
}

std::uint32_t log_current_frame_index() noexcept {
  return g_frameIndex.load(std::memory_order_relaxed);
}

bool log_register_sink(LogSinkFn fn, void *userData) noexcept {
  return register_slot(fn, nullptr, userData);
}

void log_unregister_sink(LogSinkFn fn, void *userData) noexcept {
  unregister_slot(fn, nullptr, userData);
}

bool log_register_diagnostic_sink(DiagnosticSinkFn fn,
                                  void *userData) noexcept {
  return register_slot(nullptr, fn, userData);
}

void log_unregister_diagnostic_sink(DiagnosticSinkFn fn,
                                    void *userData) noexcept {
  unregister_slot(nullptr, fn, userData);
}

} // namespace engine::core
