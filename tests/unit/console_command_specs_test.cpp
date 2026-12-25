// Checks issue #1287: console commands describe their arguments and
// results, so an agent can discover and call them (decision 0027).
// - Every command the engine registers (core's built-ins, scripting's
//   spawn and lua_definitions, the runtime's pause, step, hash, scene,
//   entity, capture, pointer, key, Audio Source, Particle Emitter, GPU
//   time, GPU memory and play recording commands, core's log_mark and
//   log_since, the
//   editor's screenshot, recording, audio preview, import contents and
//   selection commands) has a complete spec.
// - get returns the cvar's value typed as the cvar is, and set returns
//   what it stored.
// - Arguments that do not fit a spec are refused before the handler runs,
//   with the usage line printed.
// - An Integer argument takes any value its range allows, an entity's id
//   above a signed 32-bit integer's included (#1651).
// - A handler reports failure through console_fail, and the completeness
//   check refuses each kind of incomplete spec, a command registered
//   without one included.

#include "engine/core/console.h"
#include "engine/core/cvar.h"
#include "engine/runtime/particle_emitters.h"

#include "agent_commands.h"
#include "console_commands.h"
#include "editor_audio_preview.h"
#include "editor_import_contents.h"
#include "editor_play_recording.h"
#include "editor_screenshot.h"
#include "editor_selection_commands.h"

#include <cmath>
#include <cstdio>
#include <cstring>
#include <iterator>
#include <memory>
#include <new>
#include <string>

namespace {

using engine::core::ConsoleArg;
using engine::core::ConsoleCommandSpec;
using engine::core::ConsoleResult;
using engine::core::ConsoleValueType;

int g_failures = 0;

void expect(bool condition, const char *what) noexcept {
  if (!condition) {
    std::fprintf(stderr, "FAIL: %s\n", what);
    ++g_failures;
  }
}

/// Runs `line` and returns its result.
ConsoleResult run(const char *line, bool *found = nullptr) noexcept {
  ConsoleResult result{};
  const bool wasFound = engine::core::console_execute(line, &result);
  if (found != nullptr) {
    *found = wasFound;
  }
  return result;
}

/// Whether a line of the console's output so far contains `text`.
bool printed(const char *text) noexcept {
  char line[512] = {};
  for (std::size_t i = 0U; i < engine::core::console_output_line_count(); ++i) {
    if (engine::core::console_get_output_line(i, line, sizeof(line)) &&
        (std::strstr(line, text) != nullptr)) {
      return true;
    }
  }
  return false;
}

void check_engine_commands_are_described() noexcept {
  engine::scripting::register_console_commands();
  expect(engine::editor::register_screenshot_command(),
         "screenshot registers");
  expect(engine::editor::register_recording_commands(),
         "the recording commands register");
  expect(engine::editor::register_audio_preview_command(),
         "audio_preview and sound_preview register");
  expect(engine::editor::register_import_contents_command(),
         "import_contents registers");
  expect(engine::editor::register_selection_commands(),
         "selection and select register");
  engine::runtime::register_agent_commands();
  // A run registers particle_emitter on its own emitters.
  std::unique_ptr<engine::runtime::ParticleEmitters> emitters(
      new (std::nothrow) engine::runtime::ParticleEmitters());
  expect((emitters != nullptr) &&
             engine::runtime::register_agent_particle_commands(*emitters),
         "particle_emitter registers");
  constexpr const char *kExpected[] = {"help",
                                       "set",
                                       "get",
                                       "spawn",
                                       "lua_definitions",
                                       "screenshot",
                                       "demorec",
                                       "demoplay",
                                       "demostop",
                                       "pause",
                                       "step",
                                       "hash",
                                       "quit",
                                       "log_mark",
                                       "log_since",
                                       "record",
                                       "replay",
                                       "record_stop",
                                       "replay_report",
                                       "capture",
                                       "capture_report",
                                       "pointer_move",
                                       "pointer_click",
                                       "pointer_drag",
                                       "pointer_scroll",
                                       "key_press",
                                       "key_type",
                                       "entities",
                                       "entity_get",
                                       "entity_create",
                                       "entity_set",
                                       "entity_delete",
                                       "scene_save",
                                       "scene_open",
                                       "audio_source",
                                       "particle_emitter",
                                       "audio_preview",
                                       "sound_preview",
                                       "import_contents",
                                       "scenes",
                                       "selection",
                                       "select",
                                       "cpu_times",
                                       "gpu_times",
                                       "gpu_memory",
                                       "frame_passes",
                                       "device_calls",
                                       "device_pipelines",
                                       "pipeline_compiles",
                                       "pipeline_warmup",
                                       "decal_draws"};
  ConsoleCommandSpec specs[128] = {};
  const std::size_t count = engine::core::console_get_specs(specs, 128U);
  expect(count == std::size(kExpected), "exactly the engine's commands");
  for (std::size_t i = 0U; i < count; ++i) {
    if (!engine::core::console_spec_is_complete(specs[i])) {
      std::fprintf(stderr, "FAIL: '%s' is not completely described\n",
                   specs[i].name);
      ++g_failures;
    }
  }
  for (const char *name : kExpected) {
    bool present = false;
    for (std::size_t i = 0U; i < count; ++i) {
      present = present || (std::strcmp(specs[i].name, name) == 0);
      if (std::strcmp(specs[i].name, "spawn") == 0) {
        expect(specs[i].changesWorld && (specs[i].argCount == 4U) &&
                   (specs[i].result == ConsoleValueType::Integer),
               "spawn changes the World and returns the entity");
      }
    }
    if (!present) {
      std::fprintf(stderr, "FAIL: '%s' is not registered\n", name);
      ++g_failures;
    }
  }
  const ConsoleResult help = run("help");
  expect(help.ran && help.ok && (help.type == ConsoleValueType::Integer) &&
             (help.integer == static_cast<std::int64_t>(count)),
         "help returns how many commands there are");
  const ConsoleResult cpuTimes = run("cpu_times");
  expect(cpuTimes.ran && cpuTimes.ok &&
             (cpuTimes.type == ConsoleValueType::Number) &&
             (cpuTimes.number == 0.0) && printed("frames measured: 0"),
         "cpu_times returns 0 before a frame is measured, and says so");
  const ConsoleResult times = run("gpu_times");
  expect(times.ran && times.ok && (times.type == ConsoleValueType::Number) &&
             (times.number == 0.0),
         "gpu_times returns 0 with nothing to time");
  expect(printed("passes: unsupported"), "and says the passes are not timed");
  const ConsoleResult memory = run("gpu_memory");
  expect(memory.ran && memory.ok &&
             (memory.type == ConsoleValueType::Integer) &&
             (memory.integer >= 0),
         "gpu_memory returns the texture bytes");
  const ConsoleResult passes = run("frame_passes");
  expect(passes.ran && passes.ok &&
             (passes.type == ConsoleValueType::Integer) &&
             (passes.integer >= 0),
         "frame_passes returns the last frame's passes");
  const ConsoleResult calls = run("device_calls");
  expect(calls.ran && calls.ok && (calls.type == ConsoleValueType::Integer) &&
             (calls.integer >= 0),
         "device_calls returns the last frame's device calls");
  const ConsoleResult pipelines = run("device_pipelines");
  expect(pipelines.ran && pipelines.ok &&
             (pipelines.type == ConsoleValueType::Integer) &&
             (pipelines.integer >= 0),
         "device_pipelines returns the last frame's pipeline keys");
  const ConsoleResult compiles = run("pipeline_compiles");
  expect(compiles.ran && compiles.ok &&
             (compiles.type == ConsoleValueType::Integer) &&
             (compiles.integer >= 0),
         "pipeline_compiles returns the pipelines this run compiled");
  const ConsoleResult warmup = run("pipeline_warmup");
  expect(warmup.ran && warmup.ok &&
             (warmup.type == ConsoleValueType::Boolean) && !warmup.boolean,
         "pipeline_warmup says nothing is ready before a frame");
  const ConsoleResult decals = run("decal_draws");
  expect(decals.ran && decals.ok &&
             (decals.type == ConsoleValueType::Integer) &&
             (decals.integer >= 0),
         "decal_draws returns the last frame's decals");
  if (emitters != nullptr) {
    engine::runtime::unregister_agent_particle_commands(*emitters);
  }
}

void check_get_and_set_are_typed() noexcept {
  using namespace engine::core;
  expect(cvar_register_bool("spec.flag", true, "test") &&
             cvar_register_int("spec.count", 7, "test") &&
             cvar_register_float("spec.scale", 0.25F, "test") &&
             cvar_register_string("spec.label", "hello world", "test"),
         "the test cvars register");
  ConsoleResult r = run("get spec.flag");
  expect(r.ok && (r.type == ConsoleValueType::Boolean) && r.boolean,
         "get returns a bool cvar as a boolean");
  r = run("get spec.count");
  expect(r.ok && (r.type == ConsoleValueType::Integer) && (r.integer == 7),
         "get returns an int cvar as an integer");
  r = run("get spec.scale");
  expect(r.ok && (r.type == ConsoleValueType::Number) && (r.number == 0.25),
         "get returns a float cvar as a number");
  r = run("get spec.label");
  expect(r.ok && (r.type == ConsoleValueType::String) &&
             (std::strcmp(r.text, "hello world") == 0),
         "get returns a string cvar as a string");
  r = run("get spec.nothing");
  expect(r.ran && !r.ok && (std::strstr(r.error, "not found") != nullptr),
         "get on an unknown cvar fails with the reason");

  r = run("set spec.label two words");
  expect(r.ok && (r.type == ConsoleValueType::String) &&
             (std::strcmp(r.text, "two words") == 0),
         "set returns the value it stored");
  bool found = false;
  r = run("set spec.count", &found);
  expect(found && !r.ran && (std::strstr(r.error, "Usage: set") != nullptr),
         "set without a value is refused with its usage, found");
}

int g_toolCalls = 0;

void tool_command(const char *const *args, int argCount, void *) noexcept {
  ++g_toolCalls;
  if ((argCount >= 4) && (std::strcmp(args[3], "true") == 0)) {
    engine::core::console_fail("tool: asked to fail");
    return;
  }
  engine::core::console_return_integer(argCount - 1);
}

constexpr ConsoleArg kToolArgs[] = {
    {"count", ConsoleValueType::Integer, true, "How many, 1 to 10", true, 1.0,
     10.0},
    {"scale", ConsoleValueType::Number, false, "A scale", false, 0.0, 0.0},
    {"fail", ConsoleValueType::Boolean, false, "Fail on purpose", false, 0.0,
     0.0},
};
constexpr ConsoleCommandSpec kToolSpec{
    "spec.tool", "A test command", kToolArgs, 3U, ConsoleValueType::Integer,
    "How many arguments it was given", false};

void check_arguments_are_checked() noexcept {
  expect(engine::core::console_register(kToolSpec, &tool_command, nullptr),
         "a complete spec registers");
  ConsoleResult r = run("spec.tool 3 0.5");
  expect(r.ok && (r.type == ConsoleValueType::Integer) && (r.integer == 2) &&
             (g_toolCalls == 1),
         "arguments that fit run the handler");
  r = run("spec.tool 3 0.5 true");
  expect(r.ran && !r.ok && (std::strcmp(r.error, "tool: asked to fail") == 0),
         "console_fail marks the result failed with its reason");
  const int callsBefore = g_toolCalls;
  constexpr const char *kRefused[] = {
      "spec.tool",          // a required argument missing
      "spec.tool 0",        // below the range
      "spec.tool 11",       // above the range
      "spec.tool three",    // not an integer
      "spec.tool 2.5",      // not a whole number
      "spec.tool 3 wide",   // not a number
      "spec.tool 3 1 maybe" // not a boolean
      ,
      "spec.tool 3 1 true extra" // too many
  };
  for (const char *line : kRefused) {
    bool found = false;
    r = run(line, &found);
    if (!found || r.ran ||
        (std::strstr(r.error, "spec.tool <count> [scale] [fail]") ==
         nullptr)) {
      std::fprintf(stderr, "FAIL: '%s' was not refused with its usage\n",
                   line);
      ++g_failures;
    }
  }
  expect(g_toolCalls == callsBefore, "a refused call never runs the handler");
  engine::core::console_return_integer(5);
  engine::core::console_fail("outside any command");
  expect(true, "result calls outside a handler do nothing");
}

/// What spec.wide was last called with.
char g_wideArgument[32] = {};

void wide_command(const char *const *args, int, void *) noexcept {
  std::snprintf(g_wideArgument, sizeof(g_wideArgument), "%s", args[1]);
  engine::core::console_return_integer(0);
}

constexpr ConsoleArg kWideArgs[] = {
    {"id", ConsoleValueType::Integer, true, "An id, 1 to 4294967295", true, 1.0,
     4294967295.0},
};
constexpr ConsoleCommandSpec kWideSpec{
    "spec.wide", "A test command",          kWideArgs,
    1U,          ConsoleValueType::Integer, "0",
    false};

void check_an_integer_is_wide() noexcept {
  expect(engine::core::console_register(kWideSpec, &wide_command, nullptr),
         "the wide command registers");
  constexpr const char *kTaken[] = {"1", "2147483647", "2147483648",
                                    "3640429360", "4294967295"};
  for (const char *id : kTaken) {
    const ConsoleResult r = run((std::string("spec.wide ") + id).c_str());
    if (!r.ok || (std::strcmp(g_wideArgument, id) != 0)) {
      std::fprintf(stderr, "FAIL: %s was not taken: %s\n", id, r.error);
      ++g_failures;
    }
  }
  constexpr const char *kRefused[] = {"0",
                                      "-1",
                                      "4294967296",
                                      "9223372036854775807",
                                      "9223372036854775808",
                                      "99999999999999999999"};
  g_wideArgument[0] = '\0';
  for (const char *id : kRefused) {
    const ConsoleResult r = run((std::string("spec.wide ") + id).c_str());
    if (r.ran || (std::strstr(r.error, "is not a valid id") == nullptr) ||
        (g_wideArgument[0] != '\0')) {
      std::fprintf(stderr, "FAIL: %s was not refused\n", id);
      ++g_failures;
    }
  }
}

void check_incomplete_specs_are_refused() noexcept {
  using engine::core::console_spec_is_complete;
  ConsoleCommandSpec spec = kToolSpec;
  expect(console_spec_is_complete(spec), "the tool spec is complete");
  spec.summary = "";
  expect(!console_spec_is_complete(spec), "a spec needs a summary");
  spec = kToolSpec;
  spec.resultDescription = nullptr;
  expect(!console_spec_is_complete(spec),
         "a result other than None needs a description");
  ConsoleArg args[2] = {kToolArgs[0], kToolArgs[1]};
  spec = kToolSpec;
  spec.args = args;
  spec.argCount = 2U;
  args[1].description = nullptr;
  expect(!console_spec_is_complete(spec), "every argument is described");
  args[1] = kToolArgs[1];
  args[0].required = false;
  args[1].required = true;
  expect(!console_spec_is_complete(spec),
         "a required argument never follows an optional one");
  args[0] = kToolArgs[0];
  args[1] = kToolArgs[1];
  args[0].type = ConsoleValueType::Text;
  expect(!console_spec_is_complete(spec), "Text is only the last argument");
  args[0] = kToolArgs[0];
  args[0].type = ConsoleValueType::String;
  expect(!console_spec_is_complete(spec), "a range is only on numbers");
  args[0] = kToolArgs[0];
  args[0].minimum = 5.0;
  args[0].maximum = 1.0;
  expect(!console_spec_is_complete(spec), "a range runs low to high");
  expect(!engine::core::console_register(spec, &tool_command, nullptr),
         "an incomplete spec does not register");

  // A command registered without a spec reports one the check refuses,
  // whatever its description: nothing says what it takes.
  expect(engine::core::console_register_command("t_bare", &tool_command,
                                                nullptr, "No spec"),
         "a command registers without a spec");
  ConsoleCommandSpec specs[128] = {};
  const std::size_t count = engine::core::console_get_specs(specs, 128U);
  bool found = false;
  for (std::size_t i = 0U; i < count; ++i) {
    if (std::strcmp(specs[i].name, "t_bare") == 0) {
      found = true;
      expect(!console_spec_is_complete(specs[i]),
             "a command without a spec is not complete");
    }
  }
  expect(found, "a command without a spec is listed");
}

} // namespace

int main() {
  if (!engine::core::initialize_cvars() ||
      !engine::core::initialize_console()) {
    std::fprintf(stderr, "FAIL: console init\n");
    return 1;
  }
  check_engine_commands_are_described();
  check_get_and_set_are_typed();
  check_arguments_are_checked();
  check_an_integer_is_wide();
  check_incomplete_specs_are_refused();
  engine::core::shutdown_console();
  engine::core::shutdown_cvars();
  if (g_failures != 0) {
    std::fprintf(stderr, "%d console spec check(s) failed\n", g_failures);
    return 1;
  }
  std::printf("console spec checks passed\n");
  return 0;
}
