// Checks issue #1288: the MCP server answers an agent harness from the
// console registry (decision 0027).
// - initialize names the protocol revision and the server; ping answers;
//   a notification gets no reply; ids come back as the request sent them.
// - tools/list offers each completely described command, with its
//   arguments' types, ranges and required set, and its result's schema,
//   and leaves out a command with no spec.
// - tools/call runs the command and returns what it printed and its typed
//   result, including a string argument with quotes, backslashes and
//   spaces exactly as sent; a failing command comes back as isError.
// - Malformed JSON, a message that is no object, a missing method, an
//   unknown method, an unknown tool, arguments that are no object, and a
//   missing, mistyped, unknown or out-of-order argument get the JSON-RPC
//   error the protocol names, and the command does not run.

#include "engine/core/console.h"
#include "engine/core/cvar.h"
#include "engine/core/json.h"
#include "engine/core/logging.h"
#include "engine/core/mcp_server.h"

#include <cstdio>
#include <cstdlib>
#include <cstring>

namespace {

using engine::core::ConsoleArg;
using engine::core::ConsoleCommandSpec;
using engine::core::ConsoleValueType;
using engine::core::JsonParser;
using engine::core::JsonValue;
using engine::core::JsonWriter;
using engine::core::McpReply;

int g_failures = 0;
int g_handlerRuns = 0;

void expect(bool condition, const char *what) noexcept {
  if (!condition) {
    std::fprintf(stderr, "FAIL: %s\n", what);
    ++g_failures;
  }
}

// ---- commands the tests call ----

constexpr ConsoleArg kEchoArgs[] = {
    {"text", ConsoleValueType::String, true, "What to return", false, 0.0,
     0.0},
};
constexpr ConsoleCommandSpec kEchoSpec{
    "t_echo", "Prints and returns its argument", kEchoArgs, 1U,
    ConsoleValueType::String, "The argument as received", false};

void echo(const char *const *args, int argCount, void *) noexcept {
  ++g_handlerRuns;
  const char *text = (argCount > 1) ? args[1] : "";
  engine::core::console_print("echo line one");
  engine::core::console_print(text);
  engine::core::console_return_string(text);
}

constexpr ConsoleArg kScaleArgs[] = {
    {"count", ConsoleValueType::Integer, true, "How many", true, 1.0, 8.0},
    {"factor", ConsoleValueType::Number, false, "Multiplier", false, 0.0,
     0.0},
    {"loud", ConsoleValueType::Boolean, false, "Whether to shout", false, 0.0,
     0.0},
};
constexpr ConsoleCommandSpec kScaleSpec{
    "t_scale", "Multiplies a count", kScaleArgs, 3U,
    ConsoleValueType::Number, "count times factor", false};

void scale(const char *const *args, int argCount, void *) noexcept {
  ++g_handlerRuns;
  // The console checked both tokens against the spec before this runs.
  const double factor = (argCount > 2) ? std::strtod(args[2], nullptr) : 1.0;
  const double count = std::strtod(args[1], nullptr);
  engine::core::console_return_number(count * factor);
}

constexpr ConsoleCommandSpec kBreakSpec{
    "t_break", "Always fails", nullptr, 0U, ConsoleValueType::None, nullptr,
    false};

void always_fail(const char *const *, int, void *) noexcept {
  ++g_handlerRuns;
  engine::core::console_fail("t_break: nothing to break");
}

void bare(const char *const *, int, void *) noexcept { ++g_handlerRuns; }

// ---- reading responses ----

/// Parses a response; the parser is static for its scratch size.
JsonParser &parsed(const JsonWriter &out) noexcept {
  static JsonParser parser;
  if (!out.ok() || !parser.parse(out.result(), out.result_size()) ||
      (parser.root() == nullptr)) {
    std::fprintf(stderr, "FAIL: the response is not JSON\n");
    ++g_failures;
  }
  return parser;
}

/// Follows a path of object keys from the root; false when one is missing.
bool field(const JsonParser &parser, const char *const *keys, std::size_t n,
           JsonValue *out) noexcept {
  if (parser.root() == nullptr) {
    return false;
  }
  JsonValue at = *parser.root();
  for (std::size_t i = 0U; i < n; ++i) {
    if (!parser.get_object_field(at, keys[i], &at)) {
      return false;
    }
  }
  *out = at;
  return true;
}

template <std::size_t N>
bool string_at(const JsonParser &parser, const char *const (&keys)[N],
               const char *expected) noexcept {
  JsonValue value{};
  char text[512] = {};
  return field(parser, keys, N, &value) &&
         parser.copy_string_strict(value, text, sizeof(text)) &&
         (std::strcmp(text, expected) == 0);
}

template <std::size_t N>
bool int_at(const JsonParser &parser, const char *const (&keys)[N],
            std::int64_t expected) noexcept {
  JsonValue value{};
  std::int64_t number = 0;
  return field(parser, keys, N, &value) && parser.as_int64(value, &number) &&
         (number == expected);
}

template <std::size_t N>
bool bool_at(const JsonParser &parser, const char *const (&keys)[N],
             bool expected) noexcept {
  JsonValue value{};
  bool flag = false;
  return field(parser, keys, N, &value) && parser.as_bool(value, &flag) &&
         (flag == expected);
}

template <std::size_t N>
bool has(const JsonParser &parser, const char *const (&keys)[N]) noexcept {
  JsonValue value{};
  return field(parser, keys, N, &value);
}

template <std::size_t N>
bool value_at(const JsonParser &parser, const char *const (&keys)[N],
              JsonValue *out) noexcept {
  return field(parser, keys, N, out);
}

McpReply send(const char *message, JsonWriter &out) noexcept {
  return engine::core::mcp_handle_message(message, std::strlen(message), out);
}

/// Sends `message` and checks it is refused with JSON-RPC error `code`
/// without running any handler.
void expect_error(const char *message, std::int64_t code,
                  const char *what) noexcept {
  JsonWriter out;
  const int runsBefore = g_handlerRuns;
  expect(send(message, out) == McpReply::Response, what);
  const JsonParser &parser = parsed(out);
  expect(int_at(parser, {"error", "code"}, code), what);
  expect(!has(parser, {"result"}), what);
  expect(g_handlerRuns == runsBefore, what);
}

// ---- checks ----

void check_session() noexcept {
  JsonWriter out;
  expect(send(R"({"jsonrpc":"2.0","id":1,"method":"initialize","params":)"
              R"({"protocolVersion":"2025-06-18","capabilities":{},)"
              R"("clientInfo":{"name":"test","version":"1"}}})",
              out) == McpReply::Response,
         "initialize is answered");
  const JsonParser &parser = parsed(out);
  expect(string_at(parser, {"jsonrpc"}, "2.0"), "jsonrpc is 2.0");
  expect(int_at(parser, {"id"}, 1), "a number id comes back as a number");
  expect(string_at(parser, {"result", "protocolVersion"},
                   engine::core::kMcpProtocolVersion),
         "initialize names the protocol revision");
  expect(string_at(parser, {"result", "serverInfo", "name"}, "engine"),
         "initialize names the server");
  expect(bool_at(parser, {"result", "capabilities", "tools", "listChanged"},
                 false),
         "initialize offers tools");

  expect(send(R"({"jsonrpc":"2.0","method":"notifications/initialized"})",
              out) == McpReply::None,
         "a notification gets no reply");

  expect(send(R"({"jsonrpc":"2.0","id":"p-1","method":"ping"})", out) ==
             McpReply::Response,
         "ping is answered");
  const JsonParser &ping = parsed(out);
  expect(string_at(ping, {"id"}, "p-1"), "a string id comes back as a string");
  expect(has(ping, {"result"}) && !has(ping, {"error"}),
         "ping returns an empty result");
}

/// The tool named `name` in a tools/list response, or false.
bool find_tool(const JsonParser &parser, const char *name,
               JsonValue *out) noexcept {
  JsonValue tools{};
  if (!value_at(parser, {"result", "tools"}, &tools)) {
    return false;
  }
  for (std::size_t i = 0U; i < parser.array_size(tools); ++i) {
    JsonValue tool{};
    JsonValue toolName{};
    char text[64] = {};
    if (parser.get_array_element(tools, i, &tool) &&
        parser.get_object_field(tool, "name", &toolName) &&
        parser.copy_string_strict(toolName, text, sizeof(text)) &&
        (std::strcmp(text, name) == 0)) {
      *out = tool;
      return true;
    }
  }
  return false;
}

void check_tools_list() noexcept {
  JsonWriter out;
  expect(send(R"({"jsonrpc":"2.0","id":2,"method":"tools/list"})", out) ==
             McpReply::Response,
         "tools/list is answered");
  const JsonParser &parser = parsed(out);
  JsonValue tool{};
  expect(find_tool(parser, "get", &tool), "get is a tool");
  expect(find_tool(parser, "set", &tool), "set is a tool");
  expect(!find_tool(parser, "t_bare", &tool),
         "a command with no spec is no tool");

  expect(find_tool(parser, "t_scale", &tool), "t_scale is a tool");
  JsonValue schema{};
  JsonValue value{};
  char text[64] = {};
  double number = 0.0;
  expect(parser.get_object_field(tool, "inputSchema", &schema),
         "a tool has an input schema");
  JsonValue properties{};
  JsonValue count{};
  expect(parser.get_object_field(schema, "properties", &properties) &&
             parser.get_object_field(properties, "count", &count),
         "the schema lists count");
  expect(parser.get_object_field(count, "type", &value) &&
             parser.copy_string_strict(value, text, sizeof(text)) &&
             (std::strcmp(text, "integer") == 0),
         "an Integer argument is an integer");
  expect(parser.get_object_field(count, "minimum", &value) &&
             parser.as_double(value, &number) && (number == 1.0),
         "a ranged argument carries its minimum");
  expect(parser.get_object_field(count, "maximum", &value) &&
             parser.as_double(value, &number) && (number == 8.0),
         "a ranged argument carries its maximum");
  JsonValue loud{};
  expect(parser.get_object_field(properties, "loud", &loud) &&
             parser.get_object_field(loud, "type", &value) &&
             parser.copy_string_strict(value, text, sizeof(text)) &&
             (std::strcmp(text, "boolean") == 0),
         "a Boolean argument is a boolean");
  JsonValue required{};
  JsonValue first{};
  expect(parser.get_object_field(schema, "required", &required) &&
             (parser.array_size(required) == 1U) &&
             parser.get_array_element(required, 0U, &first) &&
             parser.copy_string_strict(first, text, sizeof(text)) &&
             (std::strcmp(text, "count") == 0),
         "only the required argument is required");
  bool closed = true;
  expect(parser.get_object_field(schema, "additionalProperties", &value) &&
             parser.as_bool(value, &closed) && !closed,
         "a tool takes no argument its spec does not name");
  JsonValue output{};
  expect(parser.get_object_field(tool, "outputSchema", &output) &&
             parser.get_object_field(output, "properties", &properties) &&
             parser.get_object_field(properties, "value", &value) &&
             parser.get_object_field(value, "type", &value) &&
             parser.copy_string_strict(value, text, sizeof(text)) &&
             (std::strcmp(text, "number") == 0),
         "the result schema is the result's type");

  expect(find_tool(parser, "t_break", &tool) &&
             !parser.get_object_field(tool, "outputSchema", &output),
         "a command with no result has no output schema");
  expect(find_tool(parser, "get", &tool) &&
             parser.get_object_field(tool, "outputSchema", &output) &&
             parser.get_object_field(output, "properties", &properties) &&
             parser.get_object_field(properties, "value", &value) &&
             !parser.get_object_field(value, "type", &schema),
         "an Any result has no fixed type");
}

void check_calls() noexcept {
  JsonWriter out;
  // Quotes, backslashes and spaces survive the console's tokenizer.
  const int runsBefore = g_handlerRuns;
  expect(send(R"({"jsonrpc":"2.0","id":3,"method":"tools/call","params":)"
              R"({"name":"t_echo","arguments":{"text":"a \"b\" c\\d e"}}})",
              out) == McpReply::Response,
         "tools/call is answered");
  expect(g_handlerRuns == runsBefore + 1, "the handler ran once");
  const JsonParser &echoed = parsed(out);
  expect(string_at(echoed, {"result", "structuredContent", "value"},
                   "a \"b\" c\\d e"),
         "a string argument arrives exactly as sent");
  expect(bool_at(echoed, {"result", "isError"}, false),
         "a call that succeeded is no error");
  JsonValue content{};
  JsonValue item{};
  JsonValue text{};
  char printed[256] = {};
  expect(value_at(echoed, {"result", "content"}, &content) &&
             echoed.get_array_element(content, 0U, &item) &&
             echoed.get_object_field(item, "text", &text) &&
             echoed.copy_string_strict(text, printed, sizeof(printed)) &&
             (std::strcmp(printed, "echo line one\na \"b\" c\\d e") == 0),
         "the text content is what the command printed, without the echo");

  expect(send(R"({"jsonrpc":"2.0","id":4,"method":"tools/call","params":)"
              R"({"name":"t_scale","arguments":{"count":3,"factor":2.5}}})",
              out) == McpReply::Response,
         "a call with typed arguments is answered");
  JsonValue value{};
  double number = 0.0;
  const JsonParser &scaled = parsed(out);
  expect(value_at(scaled, {"result", "structuredContent", "value"}, &value) &&
             scaled.as_double(value, &number) && (number == 7.5),
         "an Integer and a Number argument arrive as their values");

  // A Number argument reaches the command as the same double the JSON
  // held, not one cut to float precision.
  expect(send(R"({"jsonrpc":"2.0","id":41,"method":"tools/call","params":)"
              R"({"name":"t_scale","arguments":{"count":1,)"
              R"("factor":1.2345678901234567}}})",
              out) == McpReply::Response,
         "a call with a precise number is answered");
  const JsonParser &precise = parsed(out);
  expect(value_at(precise, {"result", "structuredContent", "value"}, &value) &&
             precise.as_double(value, &number) &&
             (number == 1.2345678901234567),
         "a Number argument keeps every digit of its double");

  expect(send(R"({"jsonrpc":"2.0","id":5,"method":"tools/call","params":)"
              R"({"name":"set","arguments":{"name":"t_mcp_count",)"
              R"("value":"6"}}})",
              out) == McpReply::Response,
         "set is called");
  expect(bool_at(parsed(out), {"result", "isError"}, false), "set succeeds");
  expect(send(R"({"jsonrpc":"2.0","id":6,"method":"tools/call","params":)"
              R"({"name":"get","arguments":{"name":"t_mcp_count"}}})",
              out) == McpReply::Response,
         "get is called");
  expect(int_at(parsed(out), {"result", "structuredContent", "value"}, 6),
         "get returns the integer cvar as an integer");

  expect(send(R"({"jsonrpc":"2.0","id":7,"method":"tools/call","params":)"
              R"({"name":"t_break"}})",
              out) == McpReply::Response,
         "a failing call is answered");
  const JsonParser &broken = parsed(out);
  expect(bool_at(broken, {"result", "isError"}, true),
         "a command that failed is an error result");
  expect(!has(broken, {"result", "structuredContent"}),
         "a failed call has no structured result");

  // A range the console checks: refused before the handler, as an error
  // result naming the usage rather than a protocol error.
  const int runsBeforeRange = g_handlerRuns;
  expect(send(R"({"jsonrpc":"2.0","id":8,"method":"tools/call","params":)"
              R"({"name":"t_scale","arguments":{"count":9}}})",
              out) == McpReply::Response,
         "an out-of-range call is answered");
  expect(bool_at(parsed(out), {"result", "isError"}, true),
         "an out-of-range argument is an error result");
  expect(g_handlerRuns == runsBeforeRange,
         "an out-of-range argument does not run the handler");
}

void check_errors() noexcept {
  expect_error("{not json", -32700, "malformed JSON is a parse error");
  expect_error("[1,2]", -32600, "a batch or other non-object is invalid");
  expect_error(R"({"jsonrpc":"2.0","id":9})", -32600,
               "a request with no method is invalid");
  expect_error(R"({"jsonrpc":"2.0","id":10,"method":"resources/list"})",
               -32601, "an unknown method is not found");
  expect_error(R"({"jsonrpc":"2.0","id":11,"method":"tools/call","params":)"
               R"({"name":"nope"}})",
               -32602, "an unknown tool is invalid params");
  expect_error(R"({"jsonrpc":"2.0","id":12,"method":"tools/call","params":)"
               R"({"name":"t_bare"}})",
               -32602, "a command with no spec cannot be called");
  expect_error(R"({"jsonrpc":"2.0","id":13,"method":"tools/call","params":)"
               R"({"name":"t_echo","arguments":{}}})",
               -32602, "a missing required argument is invalid params");
  expect_error(R"({"jsonrpc":"2.0","id":14,"method":"tools/call","params":)"
               R"({"name":"t_scale","arguments":{"count":"3"}}})",
               -32602, "a string for an integer is invalid params");
  expect_error(R"({"jsonrpc":"2.0","id":15,"method":"tools/call","params":)"
               R"({"name":"t_scale","arguments":{"count":2.5}}})",
               -32602, "a fraction for an integer is invalid params");
  expect_error(R"({"jsonrpc":"2.0","id":16,"method":"tools/call","params":)"
               R"({"name":"t_scale","arguments":{"count":2,"size":1}}})",
               -32602, "an unknown argument is invalid params");
  expect_error(R"({"jsonrpc":"2.0","id":17,"method":"tools/call","params":)"
               R"({"name":"t_scale","arguments":{"count":2,"loud":true}}})",
               -32602,
               "an optional argument after a missing one is invalid params");
  expect_error(R"({"jsonrpc":"2.0","id":18,"method":"tools/call"})", -32602,
               "tools/call with no params is invalid params");
  expect_error(R"({"jsonrpc":"2.0","id":19,"method":"tools/call","params":)"
               R"({"name":"t_scale","arguments":[3]}})",
               -32602, "arguments that are no object are invalid params");

  JsonWriter out;
  expect(send("{not json", out) == McpReply::Response, "parse error sent");
  JsonValue id{};
  const JsonParser &parser = parsed(out);
  expect(value_at(parser, {"id"}, &id) &&
             (id.type == JsonValue::Type::Null),
         "a parse error's id is null");
}

} // namespace

int main() {
  if (!engine::core::initialize_logging() ||
      !engine::core::initialize_cvars() ||
      !engine::core::initialize_console()) {
    std::fprintf(stderr, "FAIL: init\n");
    return 1;
  }
  expect(engine::core::console_register(kEchoSpec, &echo, nullptr),
         "t_echo registers");
  expect(engine::core::console_register(kScaleSpec, &scale, nullptr),
         "t_scale registers");
  expect(engine::core::console_register(kBreakSpec, &always_fail, nullptr),
         "t_break registers");
  expect(engine::core::console_register_command("t_bare", &bare, nullptr,
                                                "No spec"),
         "t_bare registers");
  expect(engine::core::cvar_register_int("t_mcp_count", 0, "A test count"),
         "the test cvar registers");
  check_session();
  check_tools_list();
  check_calls();
  check_errors();
  engine::core::shutdown_console();
  engine::core::shutdown_cvars();
  engine::core::shutdown_logging();
  if (g_failures != 0) {
    std::fprintf(stderr, "%d MCP protocol check(s) failed\n", g_failures);
    return 1;
  }
  std::printf("MCP protocol checks passed\n");
  return 0;
}
