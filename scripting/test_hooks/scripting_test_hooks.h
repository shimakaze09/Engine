// The scripting module's test hooks: running a script file and calling a
// function of it by name, the shortest way for a suite to drive a binding
// (the product runs scripts through the entities that carry them), and a
// look at what the module holds: the clock last published, the limits in
// force, live timers and pools, the watched files and how often script
// files are looked at.

#pragma once

#include <cstddef>
#include <cstdint>

#include "debug_bindings_test_hooks.h"
#include "engine/core/simulation_clock.h"
#include "entity_pool_bindings_test_hooks.h"
#include "lua_timers_test_hooks.h"

namespace engine::scripting {

/// Loads and runs a script file as a host script, in the namespace that
/// belongs to its path: the first load makes it, and a later load of the
/// same path runs in it again, so the file's globals persist across
/// reloads and stay invisible to other scripts. False, logged, when the
/// file does not load or its chunk raises. Main thread.
bool load_script(const char *path) noexcept;

/// Calls the global function `name` with no arguments, found in the
/// newest host script namespace that defines it, then in `shared`. False
/// when no namespace defines it or the call raises. Main thread.
bool call_script_function(const char *name) noexcept;

/// As call_script_function, passing one float argument.
bool call_script_function_float(const char *name, float arg) noexcept;

/// Replaces the read-only `engine` table with a writable copy, so a test
/// can stub engine functions from Lua for the sample modules it then
/// loads. Every script loaded after the call sees the copy; one loaded
/// before keeps the read-only table. False without a VM. Main thread.
bool allow_engine_stubs_for_tests() noexcept;

/// The clock last published; the zero clock before any publication and
/// after a run ends.
const core::SimulationClock &simulation_clock() noexcept;

/// The Lua allocator's byte limit set last (0 = unlimited).
std::size_t get_memory_limit() noexcept;

/// Files in the hot-reload watch table; a refused watch_script_file leaves
/// it as it was.
std::size_t watched_script_count() noexcept;

/// Times a script file's timestamp was read since the process started. A
/// dispatch frame reads each cached module's at most once however many
/// entities share it, and each check of the watched files reads theirs.
std::uint64_t entity_script_mtime_polls() noexcept;

} // namespace engine::scripting
