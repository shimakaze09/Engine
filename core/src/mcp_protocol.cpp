// Answers MCP messages against the console registry: initialize, ping,
// tools/list (each described command as a tool whose input and output
// schemas come from its spec) and tools/call (the arguments turned into a
// console line, run, and its output and typed result returned).

#include "engine/core/mcp_server.h"

#include "engine/core/console.h"
#include "engine/core/engine_version.h"
#include "engine/core/json.h"
#include "engine/core/logging.h"

#include <cstdio>
#include <cstring>

namespace engine::core {

namespace {

/// JSON-RPC 2.0 error codes the server answers with.
constexpr int kParseError = -32700;
constexpr int kInvalidRequest = -32600;
constexpr int kMethodNotFound = -32601;
constexpr int kInvalidParams = -32602;

/// Commands the registry holds at most (console.cpp's table).
constexpr std::size_t kMaxTools = 128U;

/// Console lines a tool call printed, joined by newlines, cut to fit.
struct Capture final {
  char text[8192] = {};
  std::size_t used = 0U;
  /// Whether console_execute's echo of the line ("> line"), always its
  /// first console line, has gone by.
  bool echoSeen = false;
};

/// Log sink that keeps what the running command printed on the console
/// channel, after the echoed command line.
void capture_console(LogLevel, const char *channel, const char *message,
                     void *user) noexcept {
  if ((channel == nullptr) || (message == nullptr) ||
      (std::strcmp(channel, "console") != 0)) {
    return;
  }
  auto *capture = static_cast<Capture *>(user);
  if (!capture->echoSeen && (std::strncmp(message, "> ", 2U) == 0)) {
    capture->echoSeen = true;
    return;
  }
  const std::size_t room = sizeof(capture->text) - 1U - capture->used;
  const int written =
      std::snprintf(capture->text + capture->used, room + 1U, "%s%s",
                    (capture->used > 0U) ? "\n" : "", message);
  if (written > 0) {
    const auto size = static_cast<std::size_t>(written);
    capture->used += (size < room) ? size : room;
  }
}

/// The JSON Schema type a console value is.
const char *json_type(ConsoleValueType type) noexcept {
  switch (type) {
  case ConsoleValueType::Boolean:
    return "boolean";
  case ConsoleValueType::Integer:
    return "integer";
  case ConsoleValueType::Number:
    return "number";
  default:
    return "string";
  }
}

/// Starts a response: the envelope and the request's id, echoed as a
/// number or a string, or null when the request had none readable.
void begin_response(JsonWriter &out, const JsonParser *parser,
                    const JsonValue *id) noexcept {
  out.reset();
  out.begin_object();
  out.write_string("jsonrpc", "2.0");
  std::int64_t number = 0;
  char text[256] = {};
  if ((parser != nullptr) && (id != nullptr) &&
      parser->as_int64(*id, &number)) {
    out.write_int64("id", number);
  } else if ((parser != nullptr) && (id != nullptr) &&
             parser->copy_string_strict(*id, text, sizeof(text))) {
    out.write_string("id", text);
  } else {
    out.write_null("id");
  }
}

void write_error(JsonWriter &out, const JsonParser *parser,
                 const JsonValue *id, int code, const char *message) noexcept {
  begin_response(out, parser, id);
  out.write_key("error");
  out.begin_object();
  out.write_int64("code", code);
  out.write_string("message", message);
  out.end_object();
  out.end_object();
}

void write_initialize(JsonWriter &out, const JsonParser &parser,
                      const JsonValue &id) noexcept {
  begin_response(out, &parser, &id);
  out.write_key("result");
  out.begin_object();
  out.write_string("protocolVersion", kMcpProtocolVersion);
  out.write_key("capabilities");
  out.begin_object();
  out.write_key("tools");
  out.begin_object();
  out.write_bool("listChanged", false);
  out.end_object();
  out.end_object();
  out.write_key("serverInfo");
  out.begin_object();
  out.write_string("name", "engine");
  out.write_string("version", engine_version_string());
  out.end_object();
  out.end_object();
  out.end_object();
}

/// One argument's schema: its type, description and range.
void write_argument_schema(JsonWriter &out, const ConsoleArg &arg) noexcept {
  out.write_key(arg.name);
  out.begin_object();
  out.write_string("type", json_type(arg.type));
  out.write_string("description", arg.description);
  if (arg.hasRange) {
    out.write_double("minimum", arg.minimum);
    out.write_double("maximum", arg.maximum);
  }
  out.end_object();
}

void write_tool(JsonWriter &out, const ConsoleCommandSpec &spec) noexcept {
  out.begin_object();
  out.write_string("name", spec.name);
  out.write_string("description", spec.summary);
  out.write_key("inputSchema");
  out.begin_object();
  out.write_string("type", "object");
  out.write_key("properties");
  out.begin_object();
  for (std::size_t i = 0U; i < spec.argCount; ++i) {
    write_argument_schema(out, spec.args[i]);
  }
  out.end_object();
  out.begin_array("required");
  for (std::size_t i = 0U; i < spec.argCount; ++i) {
    if (spec.args[i].required) {
      out.write_string_value(spec.args[i].name);
    }
  }
  out.end_array();
  out.write_bool("additionalProperties", false);
  out.end_object();
  if (spec.result != ConsoleValueType::None) {
    out.write_key("outputSchema");
    out.begin_object();
    out.write_string("type", "object");
    out.write_key("properties");
    out.begin_object();
    out.write_key("value");
    out.begin_object();
    if (spec.result != ConsoleValueType::Any) {
      out.write_string("type", json_type(spec.result));
    }
    out.write_string("description", spec.resultDescription);
    out.end_object();
    out.end_object();
    out.end_object();
  }
  out.end_object();
}

/// The registered, completely described commands; the rest are no tools.
std::size_t described_tools(ConsoleCommandSpec *out) noexcept {
  ConsoleCommandSpec all[kMaxTools] = {};
  const std::size_t count = console_get_specs(all, kMaxTools);
  std::size_t kept = 0U;
  for (std::size_t i = 0U; i < count; ++i) {
    if (console_spec_is_complete(all[i])) {
      out[kept++] = all[i];
    }
  }
  return kept;
}

void write_tools_list(JsonWriter &out, const JsonParser &parser,
                      const JsonValue &id) noexcept {
  ConsoleCommandSpec tools[kMaxTools] = {};
  const std::size_t count = described_tools(tools);
  begin_response(out, &parser, &id);
  out.write_key("result");
  out.begin_object();
  out.begin_array("tools");
  for (std::size_t i = 0U; i < count; ++i) {
    write_tool(out, tools[i]);
  }
  out.end_array();
  out.end_object();
  out.end_object();
}

/// Appends ` token` to `line`, quoted with \" and \\ escaped so the
/// console's tokenizer reads it back as one token. False when it does not
/// fit.
bool append_token(char *line, std::size_t capacity, std::size_t *used,
                  const char *token) noexcept {
  const auto put = [&](char ch) noexcept {
    if (*used + 1U >= capacity) {
      return false;
    }
    line[(*used)++] = ch;
    line[*used] = '\0';
    return true;
  };
  bool ok = put(' ') && put('"');
  for (const char *c = token; ok && (*c != '\0'); ++c) {
    ok = (((*c == '"') || (*c == '\\')) ? put('\\') : true) && put(*c);
  }
  return ok && put('"');
}

/// The console token for one JSON argument value of `type`; false when the
/// value is of another JSON type.
bool argument_token(const JsonParser &parser, const JsonValue &value,
                    ConsoleValueType type, char *token,
                    std::size_t capacity) noexcept {
  switch (type) {
  case ConsoleValueType::Boolean: {
    bool flag = false;
    return parser.as_bool(value, &flag) &&
           (std::snprintf(token, capacity, "%s", flag ? "true" : "false") > 0);
  }
  case ConsoleValueType::Integer: {
    std::int64_t number = 0;
    return parser.as_int64(value, &number) &&
           (std::snprintf(token, capacity, "%lld",
                          static_cast<long long>(number)) > 0);
  }
  case ConsoleValueType::Number: {
    double number = 0.0;
    // 17 significant digits: the double reads back exactly.
    return parser.as_double(value, &number) &&
           (std::snprintf(token, capacity, "%.17g", number) > 0);
  }
  default:
    return parser.copy_string_strict(value, token, capacity);
  }
}

/// The console line a tool call runs, or the reason it could not be built.
struct CallLine final {
  char line[512] = {};
  char error[160] = {};
};

/// Builds the console line for calling `spec` with the `arguments` object
/// (null when absent) into `out->line`. Arguments go in spec order, and an
/// optional one may be left out only when every later one is too. False,
/// with `out->error` filled, when an argument is missing, of the wrong
/// JSON type, unknown or too long.
bool build_line(const JsonParser &parser, const JsonValue *arguments,
                const ConsoleCommandSpec &spec, CallLine *out) noexcept {
  char *const line = out->line;
  const std::size_t capacity = sizeof(out->line);
  char *const error = out->error;
  const std::size_t errorCapacity = sizeof(out->error);
  std::size_t used = static_cast<std::size_t>(
      std::snprintf(line, capacity, "%s", spec.name));
  bool gap = false;
  std::size_t given = 0U;
  for (std::size_t i = 0U; i < spec.argCount; ++i) {
    const ConsoleArg &arg = spec.args[i];
    JsonValue value{};
    if ((arguments == nullptr) ||
        !parser.get_object_field(*arguments, arg.name, &value)) {
      gap = true;
      if (arg.required) {
        std::snprintf(error, errorCapacity, "'%s' is required", arg.name);
        return false;
      }
      continue;
    }
    ++given;
    char token[512] = {};
    if (gap) {
      std::snprintf(error, errorCapacity,
                    "'%s' needs every argument before it", arg.name);
      return false;
    }
    if (!argument_token(parser, value, arg.type, token, sizeof(token)) ||
        !append_token(line, capacity, &used, token)) {
      std::snprintf(error, errorCapacity, "'%s' must be a %s that fits",
                    arg.name, json_type(arg.type));
      return false;
    }
  }
  if ((arguments != nullptr) && (parser.object_size(*arguments) > given)) {
    std::snprintf(error, errorCapacity, "an argument is not one '%s' takes",
                  spec.name);
    return false;
  }
  return true;
}

/// The typed value a result carries, as structuredContent's `value`.
void write_value(JsonWriter &out, const ConsoleResult &result) noexcept {
  switch (result.type) {
  case ConsoleValueType::Boolean:
    out.write_bool("value", result.boolean);
    break;
  case ConsoleValueType::Integer:
    out.write_int64("value", result.integer);
    break;
  case ConsoleValueType::Number:
    out.write_double("value", result.number);
    break;
  default:
    out.write_string("value", result.text);
    break;
  }
}

void write_call_result(JsonWriter &out, const JsonParser &parser,
                       const JsonValue &id, const ConsoleResult &result,
                       const Capture &capture) noexcept {
  const bool failed = !result.ran || !result.ok;
  begin_response(out, &parser, &id);
  out.write_key("result");
  out.begin_object();
  out.begin_array("content");
  out.begin_object();
  out.write_string("type", "text");
  out.write_string("text", (capture.used > 0U) ? capture.text : result.error);
  out.end_object();
  out.end_array();
  if (!failed && (result.type != ConsoleValueType::None)) {
    out.write_key("structuredContent");
    out.begin_object();
    write_value(out, result);
    out.end_object();
  }
  out.write_bool("isError", failed);
  out.end_object();
  out.end_object();
}

void call_tool(JsonWriter &out, const JsonParser &parser, const JsonValue &id,
               const JsonValue *params) noexcept {
  JsonValue nameValue{};
  char name[64] = {};
  if ((params == nullptr) ||
      !parser.get_object_field(*params, "name", &nameValue) ||
      !parser.copy_string_strict(nameValue, name, sizeof(name))) {
    write_error(out, &parser, &id, kInvalidParams, "tools/call needs a name");
    return;
  }
  ConsoleCommandSpec tools[kMaxTools] = {};
  const std::size_t count = described_tools(tools);
  const ConsoleCommandSpec *spec = nullptr;
  for (std::size_t i = 0U; (i < count) && (spec == nullptr); ++i) {
    spec = (std::strcmp(tools[i].name, name) == 0) ? &tools[i] : nullptr;
  }
  if (spec == nullptr) {
    write_error(out, &parser, &id, kInvalidParams, "Unknown tool");
    return;
  }
  JsonValue arguments{};
  const bool hasArguments =
      parser.get_object_field(*params, "arguments", &arguments) &&
      (arguments.type != JsonValue::Type::Null);
  if (hasArguments && (arguments.type != JsonValue::Type::Object)) {
    write_error(out, &parser, &id, kInvalidParams,
                "tools/call arguments must be an object");
    return;
  }
  static CallLine call{};
  call = CallLine{};
  if (!build_line(parser, hasArguments ? &arguments : nullptr, *spec, &call)) {
    write_error(out, &parser, &id, kInvalidParams, call.error);
    return;
  }
  static Capture capture{};
  capture = Capture{};
  const bool listening = log_register_sink(&capture_console, &capture);
  ConsoleResult result{};
  static_cast<void>(console_execute(call.line, &result));
  if (listening) {
    log_unregister_sink(&capture_console, &capture);
  }
  write_call_result(out, parser, id, result, capture);
}

} // namespace

McpReply mcp_handle_message(const char *message, std::size_t length,
                            JsonWriter &out) noexcept {
  // One parser for the main thread's calls: its scratch is too large for
  // the stack of every call.
  static JsonParser parser;
  if ((message == nullptr) || !parser.parse(message, length) ||
      (parser.root() == nullptr)) {
    write_error(out, nullptr, nullptr, kParseError, "Parse error");
    return McpReply::Response;
  }
  // MCP 2025-06-18 has no batches: a message is one object.
  if (parser.root()->type != JsonValue::Type::Object) {
    write_error(out, nullptr, nullptr, kInvalidRequest,
                "A message is one JSON object");
    return McpReply::Response;
  }
  const JsonValue root = *parser.root();
  JsonValue id{};
  const bool hasId = parser.get_object_field(root, "id", &id);
  JsonValue methodValue{};
  char method[64] = {};
  if (!parser.get_object_field(root, "method", &methodValue) ||
      !parser.copy_string_strict(methodValue, method, sizeof(method))) {
    write_error(out, &parser, hasId ? &id : nullptr, kInvalidRequest,
                "A request needs a method");
    return McpReply::Response;
  }
  if (!hasId) {
    return McpReply::None; // a notification: never answered
  }
  JsonValue params{};
  const bool hasParams = parser.get_object_field(root, "params", &params);
  if (std::strcmp(method, "initialize") == 0) {
    write_initialize(out, parser, id);
  } else if (std::strcmp(method, "ping") == 0) {
    begin_response(out, &parser, &id);
    out.write_key("result");
    out.begin_object();
    out.end_object();
    out.end_object();
  } else if (std::strcmp(method, "tools/list") == 0) {
    write_tools_list(out, parser, id);
  } else if (std::strcmp(method, "tools/call") == 0) {
    call_tool(out, parser, id, hasParams ? &params : nullptr);
  } else {
    write_error(out, &parser, &id, kMethodNotFound, "Method not found");
  }
  return McpReply::Response;
}

} // namespace engine::core
