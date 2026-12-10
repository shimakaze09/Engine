// Checks the JSON log format (issue #1291). Every level below Fatal, under
// named and enumerated channels, writes one valid JSON object per line to
// the log file. A message holding quotes, backslashes, newlines, other
// control characters or UTF-8 decodes back byte for byte. The format name
// parses only as ENGINE_LOG_FORMAT spells it, Text lines keep their shape,
// and json_escape stops when its sink does. Fatal is not logged here,
// because it aborts the process; it goes through the same line writer.

#include "engine/core/json.h"
#include "engine/core/json_escape.h"
#include "engine/core/logging.h"

#include <array>
#include <cstdio>
#include <cstring>
#include <filesystem>
#include <fstream>
#include <string>
#include <system_error>
#include <vector>

namespace {

using engine::core::LogFormat;
using engine::core::LogLevel;

int g_failures = 0;

void expect(bool condition, const char *what) noexcept {
  if (!condition) {
    std::fprintf(stderr, "FAIL: %s\n", what);
    ++g_failures;
  }
}

/// One message and how it was logged.
struct Logged final {
  LogLevel level;
  const char *channel;
  const char *message;
};

/// Messages that stress the escaping: quotes and backslashes, the short
/// escapes, other control bytes, UTF-8, and an empty message.
constexpr std::array<const char *, 6> kMessages = {
    "plain words",
    "a \"quoted\" path C:\\Users\\x",
    "two\nlines\twith\rcarriage",
    "bell \x01 unit \x1f end",
    "\xE6\xB1\x89\xE5\xAD\x97 and \xF0\x9F\x8E\xAE",
    ""};

constexpr std::array<LogLevel, 4> kLevels = {
    LogLevel::Trace, LogLevel::Info, LogLevel::Warning, LogLevel::Error};

/// The file's lines, without their line ends. The log file is written in
/// text mode, so on Windows each line ends in "\r\n"; JSON Lines readers
/// accept either ending.
std::vector<std::string> read_lines(const std::filesystem::path &path) {
  std::vector<std::string> lines;
  std::ifstream in(path, std::ios::binary);
  std::string line;
  while (std::getline(in, line)) {
    if (!line.empty() && (line.back() == '\r')) {
      line.pop_back();
    }
    lines.push_back(line);
  }
  return lines;
}

/// The decoded string member `key` of the parsed root, or "<missing>".
std::string string_field(const engine::core::JsonParser &parser,
                         const char *key) {
  engine::core::JsonValue value{};
  std::array<char, 512> text{};
  if (!parser.get_object_field(*parser.root(), key, &value) ||
      !parser.copy_string_strict(value, text.data(), text.size())) {
    return "<missing>";
  }
  return std::string(text.data());
}

/// True when the parsed root has a whole-number member `key`.
bool has_integer(const engine::core::JsonParser &parser, const char *key) {
  engine::core::JsonValue value{};
  std::uint64_t number = 0U;
  return parser.get_object_field(*parser.root(), key, &value) &&
         parser.as_uint64(value, &number);
}

void check_json_lines(const std::filesystem::path &dir) {
  const std::filesystem::path file = dir / "json.log";
  const std::string path = file.string();
  const std::string previous = (dir / "json-previous.log").string();
  expect(engine::core::log_open_file(path.c_str(), previous.c_str()),
         "the log file opens");
  engine::core::log_set_format(LogFormat::Json);

  std::vector<Logged> logged;
  for (const LogLevel level : kLevels) {
    for (const char *message : kMessages) {
      engine::core::log_message(level, "json \"chan\"\n", message);
      logged.push_back({level, "json \"chan\"\n", message});
      engine::core::log_message(level, engine::core::LogChannel::Renderer,
                                message);
      logged.push_back(
          {level,
           engine::core::log_channel_name(engine::core::LogChannel::Renderer),
           message});
    }
  }
  engine::core::log_close_file();
  engine::core::log_set_format(LogFormat::Text);

  const std::vector<std::string> lines = read_lines(file);
  expect(lines.size() == logged.size(), "one line per message");
  for (std::size_t i = 0U; (i < lines.size()) && (i < logged.size()); ++i) {
    engine::core::JsonParser parser;
    if (!parser.parse(lines[i].data(), lines[i].size()) ||
        (parser.root() == nullptr) ||
        (parser.root()->type != engine::core::JsonValue::Type::Object)) {
      std::fprintf(stderr, "FAIL: line %zu is not a JSON object: %s\n", i,
                   lines[i].c_str());
      ++g_failures;
      continue;
    }
    expect(string_field(parser, "message") == logged[i].message,
           "the message decodes byte for byte");
    expect(string_field(parser, "channel") == logged[i].channel,
           "the channel decodes byte for byte");
    expect(string_field(parser, "level") ==
               engine::core::log_level_to_string(logged[i].level),
           "the level is its name");
    expect(string_field(parser, "time").size() == 12U,
           "the time is hh:mm:ss.mmm");
    expect(has_integer(parser, "frame") && has_integer(parser, "thread"),
           "frame and thread are whole numbers");
  }
}

void check_text_lines_keep_their_shape(const std::filesystem::path &dir) {
  const std::filesystem::path file = dir / "text.log";
  const std::string path = file.string();
  const std::string previous = (dir / "text-previous.log").string();
  expect(engine::core::log_open_file(path.c_str(), previous.c_str()),
         "the text log file opens");
  engine::core::log_message(LogLevel::Info, "chan", "said \"hi\"");
  engine::core::log_close_file();
  const std::vector<std::string> lines = read_lines(file);
  expect((lines.size() == 1U) && (lines[0].size() > 15U) &&
             (lines[0].substr(13) == "][Info][chan] said \"hi\""),
         "a Text line is [time][level][channel] message, unescaped");
}

void check_format_names() noexcept {
  LogFormat format = LogFormat::Text;
  expect(engine::core::parse_log_format("json", &format) &&
             (format == LogFormat::Json),
         "\"json\" names Json");
  expect(engine::core::parse_log_format("text", &format) &&
             (format == LogFormat::Text),
         "\"text\" names Text");
  format = LogFormat::Json;
  expect(!engine::core::parse_log_format("JSON", &format) &&
             (format == LogFormat::Json),
         "a name in another case is refused and leaves the output");
  expect(!engine::core::parse_log_format("", &format),
         "an empty name is refused");
  expect(!engine::core::parse_log_format(nullptr, &format),
         "no name is refused");
}

/// A sink that accepts `budget` calls and refuses the next.
struct CountingSink final {
  int budget = 0;
  int calls = 0;
};

bool counting_sink(const char *, std::size_t, void *user) noexcept {
  auto *sink = static_cast<CountingSink *>(user);
  ++sink->calls;
  return sink->calls <= sink->budget;
}

void check_escape_stops_with_its_sink() noexcept {
  // "a" "\n" "b" is three runs: the escape stops on the second.
  CountingSink sink{1, 0};
  expect(!engine::core::json_escape("a\nb", &counting_sink, &sink) &&
             (sink.calls == 2),
         "json_escape stops as soon as its sink refuses");
  CountingSink empty{0, 0};
  expect(engine::core::json_escape("", &counting_sink, &empty) &&
             (empty.calls == 0),
         "an empty value writes nothing");
  expect(engine::core::json_escape(nullptr, &counting_sink, &empty),
         "a null value is the empty string");
  expect(!engine::core::json_escape("x", nullptr, nullptr),
         "no sink is refused");
}

} // namespace

int main() {
  if (!engine::core::initialize_logging()) {
    std::fprintf(stderr, "FAIL: logging init\n");
    return 1;
  }
  std::error_code ec{};
  const std::filesystem::path dir =
      std::filesystem::temp_directory_path(ec) / "engine_unit_logging_json";
  std::filesystem::remove_all(dir, ec);
  std::filesystem::create_directories(dir, ec);
  check_json_lines(dir);
  check_text_lines_keep_their_shape(dir);
  check_format_names();
  check_escape_stops_with_its_sink();
  engine::core::shutdown_logging();
  expect(engine::core::log_format() == LogFormat::Text,
         "shutdown restores Text");
  std::filesystem::remove_all(dir, ec);
  if (g_failures != 0) {
    std::fprintf(stderr, "%d logging JSON check(s) failed\n", g_failures);
    return 1;
  }
  std::printf("logging JSON checks passed\n");
  return 0;
}
