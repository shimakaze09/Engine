// Implements the console commands an agent drives a run's simulation
// with, each described so the MCP server offers it as a tool:
// - pause holds the simulation, or lets it play on the clock again;
// - step runs N fixed steps with a given set of keys held, through the
//   production input path;
// - hash reads World::state_hash, the value two runs of the same calls
//   must agree on;
// - quit stops a player, so a relay's session can end the engine it
//   started;
// and the World and entity lookups the other agent command files share.

#include "agent_commands.h"

#include "engine/core/console.h"
#include "engine/core/key_names.h"
#include "engine/core/log_journal.h"
#include "engine/core/logging.h"
#include "engine/core/mcp_server.h"
#include "engine/core/platform.h"
#include "engine/runtime/editor_bridge.h"
#include "engine/runtime/sim_control.h"
#include "engine/runtime/world.h"
#include "startup_hold.h"

#include <cstdio>
#include <cstdlib>
#include <cstring>

namespace engine::runtime {

namespace {

/// The keys the last step left held down, by scancode.
bool g_heldKeys[core::kMaxKeyCode + 1] = {};

constexpr core::ConsoleArg kPauseArgs[] = {
    {"held", core::ConsoleValueType::Boolean, false,
     "true holds the simulation (the default); false lets it play on the "
     "clock",
     false, 0.0, 0.0},
};
constexpr core::ConsoleCommandSpec kPauseSpec{
    "pause",
    "Hold the simulation so only step advances it, or release it",
    kPauseArgs,
    1U,
    core::ConsoleValueType::Boolean,
    "Whether the simulation is held",
    false};

constexpr core::ConsoleArg kStepArgs[] = {
    {"count", core::ConsoleValueType::Integer, true,
     "Fixed steps to run, one a frame; the next call waits for the last",
     true, 1.0, static_cast<double>(kMaxQueuedSimulationSteps)},
    {"keys", core::ConsoleValueType::Text, false,
     "Keys held down through these steps, by the name engine.KEY_<name> "
     "uses (W A SPACE LSHIFT ...); every other key is released",
     false, 0.0, 0.0},
};
constexpr core::ConsoleCommandSpec kStepSpec{
    "step",
    "Hold the simulation and run fixed steps with the given keys held",
    kStepArgs,
    2U,
    core::ConsoleValueType::Integer,
    "The tick the steps end on",
    true};

constexpr core::ConsoleCommandSpec kQuitSpec{
    "quit",
    "Stop the player: the run ends after this frame",
    nullptr,
    0U,
    core::ConsoleValueType::Boolean,
    "True once the stop is requested",
    false};

constexpr core::ConsoleCommandSpec kHashSpec{
    "hash",
    "Read the World's state hash, the value two runs of the same steps "
    "agree on",
    nullptr,
    0U,
    core::ConsoleValueType::String,
    "World::state_hash as 16 hex digits",
    false};

void cmd_pause(const char *const *args, int argCount, void *) noexcept {
  bool held = true;
  if (argCount > 1) {
    held = (std::strcmp(args[1], "true") == 0) ||
           (std::strcmp(args[1], "1") == 0);
  }
  set_simulation_held(held);
  core::console_print(held ? "the simulation is held; step advances it"
                           : "the simulation plays on the clock");
  core::console_return_boolean(held);
}

/// Releases the held keys `wanted` leaves out, then presses the ones it
/// adds, as one frame's events. False when an event is refused.
bool apply_keys(const bool (&wanted)[core::kMaxKeyCode + 1]) noexcept {
  bool ok = true;
  for (int pass = 0; pass < 2; ++pass) {
    const bool down = (pass == 1);
    for (int key = 0; key <= core::kMaxKeyCode; ++key) {
      if ((wanted[key] == down) && (g_heldKeys[key] != down)) {
        ok = core::platform_push_key(key, down) && ok;
        g_heldKeys[key] = down;
      }
    }
  }
  return ok;
}

void cmd_step(const char *const *args, int argCount, void *) noexcept {
  if ((simulated_world() == nullptr) || !simulation_in_session()) {
    core::console_fail("step: no play session is running");
    return;
  }
  bool wanted[core::kMaxKeyCode + 1] = {};
  if (!agent_keys_or_fail("step", args, argCount, 2, wanted)) {
    return;
  }
  // The console checked the count against the spec's range already.
  const auto count =
      static_cast<std::uint32_t>(std::strtoul(args[1], nullptr, 10));
  if (!queue_simulation_steps(count)) {
    core::console_fail("step: the queue holds no more steps");
    return;
  }
  if (!apply_keys(wanted)) {
    core::console_fail("step: the platform refused a key event");
    return;
  }
  const std::uint64_t endTick =
      simulated_tick() + static_cast<std::uint64_t>(queued_simulation_steps());
  char text[64] = {};
  std::snprintf(text, sizeof(text), "stepping to tick %llu",
                static_cast<unsigned long long>(endTick));
  core::console_print(text);
  core::console_return_integer(static_cast<std::int64_t>(endTick));
}

void cmd_hash(const char *const *, int, void *) noexcept {
  const World *world = simulated_world();
  if (world == nullptr) {
    core::console_fail("hash: no run is playing");
    return;
  }
  char hex[17] = {};
  std::snprintf(hex, sizeof(hex), "%016llx",
                static_cast<unsigned long long>(world->state_hash()));
  char text[64] = {};
  std::snprintf(text, sizeof(text), "tick %llu: %s",
                static_cast<unsigned long long>(simulated_tick()), hex);
  core::console_print(text);
  core::console_return_string(hex);
}

void cmd_quit(const char *const *, int, void *) noexcept {
  // The editor asks its author about unsaved changes before it quits; an
  // agent must not skip that, so it stops only a player.
  if (editor_bridge() != nullptr) {
    core::console_fail("quit refused: the editor quits through its own "
                       "unsaved-changes check");
    return;
  }
  core::log_message(core::LogLevel::Info, "agent",
                    "an agent asked the player to stop");
  core::request_platform_quit();
  core::console_return_boolean(true);
}

/// Holds the agent's next call while the first scene does not show yet, a
/// step's frames remain, a capture waits for its frame, the window has
/// pointer steps, keys or text to answer or an opened scene waits to
/// replace the World.
bool agent_work_running(void *startup) noexcept {
  const auto *hold = static_cast<const StartupHold *>(startup);
  return ((hold != nullptr) && hold->holds()) ||
         (simulation_in_session() && (queued_simulation_steps() > 0U)) ||
         agent_capture_pending() || agent_pointer_pending() ||
         agent_keyboard_pending() || agent_scene_change_pending();
}

} // namespace

bool agent_path_stays_inside(const char *path) noexcept {
  if ((path == nullptr) || (path[0] == '\0') || (path[0] == '/') ||
      (path[0] == '\\') || (path[1] == ':')) {
    return false;
  }
  for (const char *at = path; *at != '\0';) {
    const std::size_t length = std::strcspn(at, "/\\");
    if ((length == 2U) && (at[0] == '.') && (at[1] == '.')) {
      return false;
    }
    at += length;
    at += (*at != '\0') ? 1 : 0;
  }
  return true;
}

bool agent_keys_or_fail(const char *command, const char *const *args,
                        int argCount, int first,
                        bool (&wanted)[core::kMaxKeyCode + 1]) noexcept {
  for (int i = first; i < argCount; ++i) {
    const char *at = args[i];
    while (*at != '\0') {
      while (*at == ' ') {
        ++at;
      }
      const std::size_t length = std::strcspn(at, " ");
      if (length == 0U) {
        break;
      }
      char name[16] = {};
      core::KeyScancode scancode = 0;
      const bool fits = length < sizeof(name);
      if (fits) {
        std::memcpy(name, at, length);
      }
      if (!fits || !core::key_from_name(name, &scancode)) {
        char reason[96] = {};
        std::snprintf(reason, sizeof(reason),
                      "%s: '%.*s' names no key (W, SPACE, LSHIFT, ...)",
                      command, static_cast<int>((length < 32U) ? length : 32U),
                      at);
        core::console_fail(reason);
        return false;
      }
      wanted[scancode] = true;
      at += length;
    }
  }
  return true;
}

World *agent_world_or_fail(const char *command) noexcept {
  World *world = simulated_world();
  if (world == nullptr) {
    char text[96] = {};
    std::snprintf(text, sizeof(text), "%s: no run is playing", command);
    core::console_fail(text);
  }
  return world;
}

Entity agent_entity_or_fail(const World &world, const char *command,
                            const char *token) noexcept {
  const auto id = static_cast<PersistentId>(std::strtoul(token, nullptr, 10));
  const Entity entity = world.find_entity_by_persistent_id(id);
  if (entity == kInvalidEntity) {
    char text[96] = {};
    std::snprintf(text, sizeof(text), "%s: no entity has id %s", command,
                  token);
    core::console_fail(text);
  }
  return entity;
}

void register_agent_commands(StartupHold *startup) noexcept {
  // A new run's input starts with every key up.
  std::memset(g_heldKeys, 0, sizeof(g_heldKeys));
  static_cast<void>(core::console_register(kPauseSpec, &cmd_pause, nullptr));
  static_cast<void>(core::console_register(kStepSpec, &cmd_step, nullptr));
  static_cast<void>(core::console_register(kHashSpec, &cmd_hash, nullptr));
  static_cast<void>(core::console_register(kQuitSpec, &cmd_quit, nullptr));
  core::register_log_journal_commands();
  register_agent_replay_commands();
  register_agent_capture_commands();
  register_agent_pointer_commands();
  register_agent_keyboard_commands();
  register_agent_scene_commands();
  register_agent_audio_commands();
  register_agent_cpu_commands();
  register_agent_render_commands();
  core::mcp_set_hold(&agent_work_running, startup);
}

void unregister_agent_hold() noexcept { core::mcp_set_hold(nullptr, nullptr); }

} // namespace engine::runtime
