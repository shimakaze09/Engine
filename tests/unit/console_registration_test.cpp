// Verifies the console's registration lifetime (console.h): a command
// registered on state its host owns can be taken back with
// console_unregister, only by the registration that holds that state; a
// freed slot is reused, so registering and unregistering every run never
// fills the 128-command table; and console_register_replacing hands a
// command to the newest registration with the same handler, which an older
// host's unregister then leaves alone.

#include "../test_harness.h"

#include "engine/core/console.h"
#include "engine/core/cvar.h"

#include <cstdio>

namespace {

namespace core = engine::core;

engine::tests::TestContext g_tests;

/// The table's capacity, from console.cpp.
constexpr int kMaxCommands = 128;

/// Returns the integer its registration was given.
void return_tag(const char *const *, int, void *userData) noexcept {
  core::console_return_integer(*static_cast<const int *>(userData));
}

void return_minus_one(const char *const *, int, void *) noexcept {
  core::console_return_integer(-1);
}

constexpr core::ConsoleCommandSpec kTagSpec{
    "tag", "Returns its registration's tag", nullptr, 0U,
    core::ConsoleValueType::Integer, "The tag", false};

/// The integer `tag` returns, or -100 when the line is refused or fails.
std::int64_t run_tag() noexcept {
  core::ConsoleResult result{};
  return (core::console_execute("tag", &result) && result.ok)
             ? result.integer
             : -100;
}

void check_unregister() noexcept {
  int first = 1;
  int other = 2;
  g_tests.check(core::console_register(kTagSpec, &return_tag, &first),
                "a command registers");
  g_tests.check(!core::console_unregister("tag", &other),
                "another holder cannot take it back");
  g_tests.check(run_tag() == 1, "and it still runs on its own state");
  g_tests.check(core::console_unregister("tag", &first),
                "its holder takes it back");
  core::ConsoleResult result{};
  g_tests.check(!core::console_execute("tag", &result) && !result.ran,
                "a command taken back no longer runs");
  g_tests.check(!core::console_unregister("tag", &first),
                "taking it back twice changes nothing");
  g_tests.check(core::console_register(kTagSpec, &return_tag, &other) &&
                    (run_tag() == 2),
                "it registers again, on new state");
  static_cast<void>(core::console_unregister("tag", &other));
}

void check_slot_reuse() noexcept {
  // Fill what the built-in commands leave of the table.
  static char names[kMaxCommands][16] = {};
  int registered = 0;
  for (int i = 0; i < kMaxCommands; ++i) {
    std::snprintf(names[i], sizeof(names[i]), "filler%d", i);
    if (!core::console_register_command(names[i], &return_minus_one, nullptr,
                                        "fills the table")) {
      break;
    }
    ++registered;
  }
  int tag = 3;
  g_tests.check((registered > 0) && (registered < kMaxCommands),
                "the fillers fill the table");
  g_tests.check(!core::console_register(kTagSpec, &return_tag, &tag),
                "a full table refuses another command");
  g_tests.check((registered > 0) &&
                    core::console_unregister(names[registered - 1], nullptr),
                "a filler is taken back");
  g_tests.check(core::console_register(kTagSpec, &return_tag, &tag) &&
                    (run_tag() == 3),
                "the freed slot takes the next command");
  bool churned = true;
  for (int run = 0; run < 3 * kMaxCommands; ++run) {
    churned = churned && core::console_unregister("tag", &tag) &&
              core::console_register(kTagSpec, &return_tag, &tag);
  }
  g_tests.check(churned && (run_tag() == 3),
                "registering and unregistering every run never fills it");
  static_cast<void>(core::console_unregister("tag", &tag));
  for (int i = 0; i < registered; ++i) {
    static_cast<void>(core::console_unregister(names[i], nullptr));
  }
}

void check_replacing() noexcept {
  int older = 4;
  int newer = 5;
  g_tests.check(core::console_register_replacing(kTagSpec, &return_tag,
                                                 &older) &&
                    (run_tag() == 4),
                "a replacing registration registers when none is there");
  g_tests.check(core::console_register_replacing(kTagSpec, &return_tag,
                                                 &newer) &&
                    (run_tag() == 5),
                "the newest registration wins");
  g_tests.check(!core::console_register_replacing(kTagSpec, &return_minus_one,
                                                  &older) &&
                    (run_tag() == 5),
                "another handler cannot take the name");
  g_tests.check(!core::console_unregister("tag", &older) && (run_tag() == 5),
                "the older holder's unregister leaves the newer one");
  g_tests.check(core::console_unregister("tag", &newer),
                "the newer holder takes it back");
}

} // namespace

/// Runs the console registration checks.
int main() {
  core::initialize_cvars();
  if (!core::initialize_console()) {
    std::fprintf(stderr, "the console did not initialize\n");
    return 1;
  }
  check_unregister();
  check_slot_reuse();
  check_replacing();
  core::shutdown_console();
  core::shutdown_cvars();
  return g_tests.finish("console_registration");
}
