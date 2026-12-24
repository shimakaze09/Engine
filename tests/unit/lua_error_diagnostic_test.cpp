// Pins that a Lua error reaches the diagnostic sinks as a record naming
// the script and line Lua reported, through the production load and
// error-logging path, so the editor console navigates without parsing
// the message text. A project's script is named whole, by its path in the
// project, wherever the project's folder is.

#include <cstdio>
#include <cstring>
#include <filesystem>
#include <string>
#include <system_error>

#include "../test_harness.h"
#include "engine/core/diagnostic.h"
#include "engine/core/logging.h"
#include "engine/core/vfs.h"
#include "engine/math/script_behaviours.h"
#include "engine/scripting/scripting.h"
#include "scripting_test_hooks.h"

namespace {

constexpr const char *kScriptPath = "lua_error_diagnostic_test.lua";

engine::core::Diagnostic g_last{};
int g_scriptingRecords = 0;
/// The last Info line of the scripting channel, which is where print writes.
char g_printed[engine::core::Diagnostic::kMaxMessage] = {};

void capture(const engine::core::Diagnostic &record, void *) noexcept {
  if (std::strcmp(record.channel, "scripting") == 0) {
    g_last = record;
    ++g_scriptingRecords;
    if (record.level == engine::core::LogLevel::Info) {
      std::snprintf(g_printed, sizeof(g_printed), "%s", record.message);
    }
  }
}

bool write_script(const char *code, const char *path = kScriptPath) noexcept {
  FILE *file = nullptr;
#ifdef _WIN32
  if (fopen_s(&file, path, "wb") != 0) {
    file = nullptr;
  }
#else
  file = std::fopen(path, "wb");
#endif
  if (file == nullptr) {
    return false;
  }
  const std::size_t length = std::strlen(code);
  const bool ok = (std::fwrite(code, 1U, length, file) == length);
  std::fclose(file);
  return ok;
}

/// A script named by the longest path a component holds, in a project
/// whose folder has an ordinary name (#1621): Lua described both by their
/// last 56 bytes, so the message, the record and the traceback named a
/// file that does not exist.
void check_project_script_is_named_whole(engine::tests::TestContext &ctx) {
  constexpr std::size_t kLongest =
      engine::math::ScriptBehaviour::kMaxPathLength;
  std::string path = "assets/scripts/";
  path.append(kLongest - path.size() - 4U, 'n');
  path += ".lua";

  std::error_code ec{};
  const std::filesystem::path project =
      std::filesystem::absolute("lua error project", ec);
  std::filesystem::create_directories(project / "scripts", ec);
  const std::string file =
      (project / path.substr(std::strlen("assets/"))).string();
  ctx.check(!ec && engine::core::initialize_vfs() &&
                engine::core::mount("assets", project.string().c_str()) &&
                write_script("print('hello')\n"
                             "local function strike()\n"
                             "  error('no target')\n"
                             "end\n"
                             "strike()\n",
                             file.c_str()),
            "write the project's script");

  ctx.check(!engine::scripting::load_script(path.c_str()),
            "the project's script fails to load");
  const std::string message = g_last.message;
  ctx.check(
      message.starts_with("lua error (load_script): " + path + ":3: no target"),
      "the error names the script whole, by its path in the project");
  ctx.check((path == g_last.path) && (g_last.line == 3),
            "and so does the record the Log selects it by");
  ctx.check(message.find("\t" + path + ":5: in ") != std::string::npos,
            "and every line of the traceback");
  ctx.check(message.find(project.filename().string()) == std::string::npos,
            "and none of them says where the project is");
  ctx.check(path + ":1: hello" == g_printed, "print names the script alike");
  std::printf("project script error: %s\nprinted: %s\n", message.c_str(),
              g_printed);

  ctx.check(!engine::scripting::load_script("assets/scripts/gone.lua"),
            "a script that is not there fails to load");
  std::printf("missing script error: %s\n", g_last.message);
  constexpr const char *kMissing =
      "lua error (load_script): cannot open assets/scripts/gone.lua: ";
  ctx.check(
      (std::strncmp(g_last.message, kMissing, std::strlen(kMissing)) == 0) &&
          (g_last.message[std::strlen(kMissing)] != '\0'),
      "and its error names it the same way, with the reason");

  engine::core::shutdown_vfs();
  std::filesystem::remove_all(project, ec);
}

/// What a script may open with before its first line of Lua: the byte order
/// mark Windows editors write, and a first line for a shell to read. Neither
/// is Lua, and neither moves the lines after it.
void check_script_preamble(engine::tests::TestContext &ctx) {
  constexpr const char *kMark = "\xEF\xBB\xBF";
  constexpr const char *kShellLine = "#!/usr/bin/env lua\r\n";
  constexpr const char *kBody = "local x = 1\r\nerror('late')\r\n";
  struct Case final {
    std::string text;
    int line;
    const char *name;
  };
  const Case cases[] = {
      {std::string(kMark) + kBody, 2, "a byte order mark is skipped"},
      {std::string(kShellLine) + kBody, 3, "a shell line is skipped"},
      {std::string(kMark) + kShellLine + kBody, 3, "and so are both"},
  };
  for (const Case &one : cases) {
    const bool failed = write_script(one.text.c_str()) &&
                        !engine::scripting::load_script(kScriptPath);
    ctx.check(failed && (g_last.line == one.line) &&
                  (std::strstr(g_last.message, "late") != nullptr),
              one.name);
  }
  for (const char *empty : {"", "#", "#!lua\n"}) {
    ctx.check(write_script(empty) &&
                  engine::scripting::load_script(kScriptPath),
              "a script with no Lua in it loads and does nothing");
  }
}

} // namespace

/// Runs this executable or test program.
int main() {
  engine::tests::TestContext ctx;
  ctx.check(engine::core::initialize_logging(), "initialize logging");
  ctx.check(engine::core::log_register_diagnostic_sink(&capture, nullptr),
            "register the record sink");
  ctx.check(engine::scripting::initialize_scripting(), "initialize scripting");

  // A runtime error on the third line: Lua's own "<chunk>:<line>:" prefix
  // is what the record's path and line are read from.
  ctx.check(write_script("local x = 1\nlocal y = 2\nerror('boom')\n"),
            "write the failing script");
  g_scriptingRecords = 0;
  ctx.check(!engine::scripting::load_script(kScriptPath),
            "the failing script fails to load");
  ctx.check(g_scriptingRecords >= 1, "the failure reached the record sink");
  const std::size_t pathLength = std::strlen(g_last.path);
  const std::size_t nameLength = std::strlen(kScriptPath);
  ctx.check((pathLength >= nameLength) &&
                (std::strcmp(g_last.path + (pathLength - nameLength),
                             kScriptPath) == 0),
            "the record names the script");
  ctx.check(g_last.line == 3, "the record carries Lua's line");
  ctx.check(g_last.level == engine::core::LogLevel::Error, "it is an error");
  ctx.check(std::strstr(g_last.message, "boom") != nullptr,
            "the message text is the Lua error");

  // An error two calls deep logs the call chain that reached it. The
  // traceback used to be built after lua_pcall had unwound the stack, so
  // it described only the logger's own call and named no script frame.
  ctx.check(write_script("local function inner()\n"
                         "  error('deep')\n"
                         "end\n"
                         "local function outer()\n"
                         "  inner()\n"
                         "end\n"
                         "outer()\n"),
            "write the nested failing script");
  g_scriptingRecords = 0;
  ctx.check(!engine::scripting::load_script(kScriptPath),
            "the nested failing script fails to load");
  std::printf("nested error record: %s\n", g_last.message);
  ctx.check((g_scriptingRecords >= 1) && (g_last.line == 2),
            "the record names the line that raised");
  ctx.check(std::strstr(g_last.message, "'inner'") != nullptr,
            "the traceback names the function that raised");
  ctx.check(std::strstr(g_last.message, "'outer'") != nullptr,
            "the traceback names its caller");
  ctx.check(std::strstr(g_last.message, "lua_error_diagnostic_test.lua:5:") !=
                nullptr,
            "the traceback gives the caller's line");

  // A coroutine that fails keeps its frames, so its error carries the
  // coroutine's own call chain, read from the coroutine.
  ctx.check(write_script("local function failing()\n"
                         "  error('in coroutine')\n"
                         "end\n"
                         "engine.start_coroutine(function()\n"
                         "  failing()\n"
                         "end)\n"),
            "write the failing coroutine script");
  g_scriptingRecords = 0;
  static_cast<void>(engine::scripting::load_script(kScriptPath));
  ctx.check((g_scriptingRecords >= 1) &&
                (std::strstr(g_last.message, "in coroutine") != nullptr) &&
                (std::strstr(g_last.message, "'failing'") != nullptr),
            "a coroutine's error names the function that raised in it");

  // A syntax error is reported the same way, on its own line.
  ctx.check(write_script("local ok = true\nthis is not lua\n"),
            "write the unparsable script");
  g_scriptingRecords = 0;
  ctx.check(!engine::scripting::load_script(kScriptPath),
            "the unparsable script fails to load");
  ctx.check((g_scriptingRecords >= 1) && (g_last.line == 2),
            "a syntax error names its line");

  check_script_preamble(ctx);
  check_project_script_is_named_whole(ctx);

  engine::scripting::shutdown_scripting();
  engine::core::log_unregister_diagnostic_sink(&capture, nullptr);
  engine::core::shutdown_logging();
  static_cast<void>(std::remove(kScriptPath));
  return ctx.finish("lua_error_diagnostic");
}
