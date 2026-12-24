// Implements the player's entry point: the executable that runs a game
// without the editor, as Unity's player build and Godot's export template
// do (docs/decisions/0016, point 4). It links engine_runtime and nothing
// from editor/, opens the project named on its command line (with none,
// the sample beside it), and plays its startup scene in a window titled
// with the project's name; --headless runs it without a window and
// --max-frames stops it after it has shown that many frames, or run them
// without a window, for tests and servers;
// --mcp serves the Model Context Protocol on standard input and output, so
// an agent harness can drive it, with the simulation held until the agent
// steps it, and stops when the harness closes; --mcp-port serves it on a
// loopback port while the game runs. It
// prints to the terminal it was started from, if any, and says why in an
// error box when it cannot start (on the terminal alone when headless,
// frame-limited or serving MCP, which run unattended). On the web it is
// the shared page, whose content is preloaded at the engine's default
// paths.

#include "engine/core/command_line.h"
#include "engine/core/logging.h"
#include "engine/core/mcp_server.h"
#include "engine/core/platform.h"
#include "engine/engine.h"
#include "engine/project.h"
#include "engine/runtime/sim_control.h"

#include <cstdint>
#include <cstdio>
#include <cstring>

namespace {

constexpr engine::core::CommandLineOption kOptions[] = {
    {"headless", engine::core::CommandLineOptionKind::Flag},
    {"max-frames", engine::core::CommandLineOptionKind::Value},
    {"mcp", engine::core::CommandLineOptionKind::Flag},
    {"mcp-port", engine::core::CommandLineOptionKind::Value},
};

constexpr const char *kUsage =
    "Usage: engine_player [--headless] [--max-frames <count>] [--mcp] "
    "[--mcp-port <port>] [<project directory or .project file>]";

/// Says why the player cannot start on the terminal and, unless the run is
/// unattended, in an error box, naming the log when there is one. Returns
/// the bootstrap failure code.
int fail_to_start(const char *title, const char *message) noexcept {
  char text[1024] = {};
  const char *logPath = engine::core::log_file_path();
  std::snprintf(text, sizeof(text), "%s%s%s", message,
                (logPath[0] != '\0') ? "\n\nThe log says why:\n" : "", logPath);
  std::fprintf(stderr, "%s\n", text);
  engine::core::platform_show_error_box(title, text);
  return static_cast<int>(engine::ExitCode::BootstrapFailed);
}

/// True when an argument is the option `name` or `name=value`, read
/// before the command line is parsed so a line the parser refuses still
/// honours it. A longer option sharing the name's start (--mcp-port for
/// --mcp) is another option.
bool asks_for(int argc, char **argv, const char *name) noexcept {
  const std::size_t length = std::strlen(name);
  for (int i = 1; i < argc; ++i) {
    if ((argv[i] != nullptr) && (std::strncmp(argv[i], name, length) == 0) &&
        ((argv[i][length] == '\0') || (argv[i][length] == '='))) {
      return true;
    }
  }
  return false;
}

/// What the command line asks of this run.
struct PlayerOptions final {
  bool headless = false;
  bool mcp = false;
  std::uint32_t maxFrames = 0U;
  bool serveSocket = false;
  std::uint16_t mcpPort = 0U;
  /// The project to open, pointing into argv; null for none named.
  const char *projectPath = nullptr;
};

/// Sets the run up before anything can write: a headless, frame-limited
/// or MCP run is a test's, a server's or an agent's, with no one there to
/// click an error box away, and under MCP stdout belongs to the protocol
/// from the first line, so bootstrap's log lines and any library's output
/// go to stderr.
void prepare_streams(int argc, char **argv,
                     const PlayerOptions &options) noexcept {
  if (options.headless || options.mcp ||
      asks_for(argc, argv, "--max-frames")) {
    engine::core::platform_set_unattended(true);
  }
  if (options.mcp) {
    static_cast<void>(engine::core::mcp_stdio_claim_stdout());
    engine::core::log_set_console_stream(
        engine::core::LogConsoleStream::Stderr);
  }
}

/// Reads the command line into `options`; false, after saying which
/// argument is wrong and why, when one will not read.
bool read_options(int argc, char **argv, PlayerOptions *options) noexcept {
  const auto commandLine = engine::core::parse_command_line(
      argc, argv, kOptions, sizeof(kOptions) / sizeof(kOptions[0]), 1U);
  const char *badArgument = nullptr;
  const char *reason = nullptr;
  if (!commandLine.has_value()) {
    const engine::core::CommandLineFailure failure = commandLine.error();
    badArgument = (failure.argumentIndex > 0) ? argv[failure.argumentIndex]
                                              : "engine_player";
    reason = engine::core::command_line_failure_text(failure.kind);
  } else if (commandLine->has("max-frames") &&
             !engine::core::parse_frame_count(commandLine->value("max-frames"),
                                              &options->maxFrames)) {
    badArgument = "--max-frames";
    reason = "the frame count must be a positive whole number";
  } else if (commandLine->has("mcp-port") &&
             !engine::core::parse_port_number(commandLine->value("mcp-port"),
                                              &options->mcpPort)) {
    badArgument = "--mcp-port";
    reason = "the port must be a whole number from 0 to 65535";
  }
  if (reason != nullptr) {
    char message[512] = {};
    std::snprintf(message, sizeof(message), "%s: %s\n\n%s", badArgument, reason,
                  kUsage);
    std::fprintf(stderr, "%s\n", message);
    engine::core::platform_show_error_box("Engine Player", message);
    return false;
  }
  options->serveSocket = commandLine->has("mcp-port");
  options->projectPath = commandLine->positional(0U);
  return true;
}

/// Opens the named project, or with none the sample bundled beside the
/// player, into `project` and `config`, and sets the window title to its
/// name. False, after saying why, when the project will not open.
bool open_player_project(const char *projectPath,
                         engine::ProjectStorage *project,
                         engine::EngineConfig *config) noexcept {
  char bundled[600] = {};
  if ((projectPath == nullptr) &&
      engine::find_bundled_sample_project(bundled, sizeof(bundled))) {
    projectPath = bundled;
  }
  config->core.platform.title = "Engine Player";
  if (projectPath == nullptr) {
    return true;
  }
  const auto opened = engine::open_project(projectPath, project, config);
  if (!opened.has_value()) {
    char message[768] = {};
    std::snprintf(message, sizeof(message),
                  "The game could not be opened.\n\n%.400s: %s", projectPath,
                  engine::project_open_failure_text(opened.error().kind));
    static_cast<void>(fail_to_start("Engine Player", message));
    return false;
  }
  config->core.platform.title = project->document.name;
  return true;
}

/// Starts the MCP servers the run asked for, runs it and shuts it down;
/// returns the exit code. A socket server an agent asked for and cannot
/// have fails the start, rather than running a game nothing can reach.
int serve_and_run(const PlayerOptions &options, const char *title) noexcept {
  if (options.mcp) {
    static_cast<void>(engine::core::mcp_stdio_start());
    // The agent owns time: nothing simulates until it steps, so no step
    // depends on how long the harness takes to send its first call.
    engine::runtime::set_simulation_held(true);
  }
  if (options.serveSocket &&
      !engine::core::mcp_socket_start(options.mcpPort)) {
    engine::shutdown();
    return fail_to_start(title, "The MCP port could not be opened.");
  }
  const engine::RunResult result = engine::run(options.maxFrames);
  engine::core::mcp_socket_stop();
  engine::core::mcp_stdio_stop();
  engine::shutdown();
  return engine::run_result_exit_code(result);
}

} // namespace

/// Runs the player.
int main(int argc, char **argv) {
  static_cast<void>(engine::core::platform_attach_parent_console());
  PlayerOptions options{};
  options.headless = asks_for(argc, argv, "--headless");
  options.mcp = asks_for(argc, argv, "--mcp");
  prepare_streams(argc, argv, options);
  if (!read_options(argc, argv, &options)) {
    return static_cast<int>(engine::ExitCode::BootstrapFailed);
  }

  // Static: about 18 KB, and the config points into it until bootstrap has
  // copied what it keeps.
  static engine::ProjectStorage project{};
  engine::EngineConfig config{};
  config.playerMode = true;
  config.core.platform.headless = options.headless;
  if (!open_player_project(options.projectPath, &project, &config)) {
    return static_cast<int>(engine::ExitCode::BootstrapFailed);
  }
  const char *const title = config.core.platform.title;
  if (!engine::bootstrap(config)) {
    return fail_to_start(title, "The game could not start.");
  }
  char running[256] = {};
  std::snprintf(running, sizeof(running), "player: running '%s'", title);
  engine::core::log_message(engine::core::LogLevel::Info, "player", running);
  return serve_and_run(options, title);
}
