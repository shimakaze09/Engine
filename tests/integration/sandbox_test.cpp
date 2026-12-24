// Integration tests for Lua sandboxing (P1-M2-G2).
// Tests: restricted globals, CPU instruction limit, memory limit, removed
// file loaders, text-only chunk loading, and the console spawn command's
// path jail.

#include <cstdio>
#include <cstring>
#include <filesystem>
#include <memory>
#include <new>

#include "../scripting_clock.h"
#include "engine/core/console.h"
#include "engine/core/logging.h"
#include "engine/core/service_locator.h"
#include "engine/runtime/prefab_serializer.h"
#include "engine/runtime/scripting_bridge.h"
#include "engine/runtime/world.h"
#include "engine/scripting/script_limits.h"
#include "engine/scripting/scripting.h"
#include "scripting_test_hooks.h"

namespace {

static const char *kTempScript = "sandbox_test.lua";

/// Writes script data.
bool write_script(const char *code) noexcept {
  FILE *f = nullptr;
#ifdef _WIN32
  if (fopen_s(&f, kTempScript, "w") != 0 || f == nullptr) {
    return false;
  }
#else
  f = std::fopen(kTempScript, "w");
  if (f == nullptr) {
    return false;
  }
#endif
  std::fputs(code, f);
  std::fclose(f);
  return true;
}

void remove_script() noexcept { std::remove(kTempScript); }

// -----------------------------------------------------------------------
// 1. io / os are NOT available in the sandbox
// -----------------------------------------------------------------------
bool test_io_blocked() noexcept {
  engine::scripting::initialize_scripting();
  auto world = std::unique_ptr<engine::runtime::World>(
      new (std::nothrow) engine::runtime::World());
  if (!world) {
    return false;
  }
  engine::core::ServiceLocator serviceLocator{};
  engine::runtime::bind_scripting_runtime(world.get(), serviceLocator);

  const char *code = "-- Try to access io.open — should fail.\n"
                     "local ok, err = pcall(function()\n"
                     "  local f = io.open('test.txt', 'w')\n"
                     "end)\n"
                     "if ok then\n"
                     "  error('io.open should not be available')\n"
                     "end\n"
                     "\n"
                     "-- Try to access os.execute — should fail.\n"
                     "local ok2, err2 = pcall(function()\n"
                     "  os.execute('echo hello')\n"
                     "end)\n"
                     "if ok2 then\n"
                     "  error('os.execute should not be available')\n"
                     "end\n";

  if (!write_script(code)) {
    return false;
  }

  // If the sandbox works, load_script succeeds (errors are caught by pcall
  // inside the script).
  bool result = engine::scripting::load_script(kTempScript);
  remove_script();
  engine::scripting::shutdown_scripting();
  return result;
}

// -----------------------------------------------------------------------
// 2. Safe globals (math, string, table, engine) ARE available
// -----------------------------------------------------------------------
bool test_safe_globals_available() noexcept {
  engine::scripting::initialize_scripting();
  auto world = std::unique_ptr<engine::runtime::World>(
      new (std::nothrow) engine::runtime::World());
  if (!world) {
    return false;
  }
  engine::core::ServiceLocator serviceLocator{};
  engine::runtime::bind_scripting_runtime(world.get(), serviceLocator);

  const char *code =
      "assert(type(math) == 'table', 'math missing')\n"
      "assert(type(string) == 'table', 'string missing')\n"
      "assert(type(table) == 'table', 'table missing')\n"
      "assert(type(pairs) == 'function', 'pairs missing')\n"
      "assert(type(ipairs) == 'function', 'ipairs missing')\n"
      "assert(type(tostring) == 'function', 'tostring missing')\n"
      "assert(type(tonumber) == 'function', 'tonumber missing')\n"
      "assert(type(pcall) == 'function', 'pcall missing')\n"
      "assert(type(error) == 'function', 'error missing')\n"
      "assert(type(engine) == 'table', 'engine missing')\n"
      "assert(type(coroutine) == 'table', 'coroutine missing')\n"
      "assert(math.sqrt(4) == 2, 'math.sqrt broken')\n";

  if (!write_script(code)) {
    return false;
  }

  bool result = engine::scripting::load_script(kTempScript);
  remove_script();
  engine::scripting::shutdown_scripting();
  return result;
}

// -----------------------------------------------------------------------
// 3. Infinite loop is terminated by instruction limit
// -----------------------------------------------------------------------
bool test_instruction_limit() noexcept {
  engine::scripting::initialize_scripting();
  auto world = std::unique_ptr<engine::runtime::World>(
      new (std::nothrow) engine::runtime::World());
  if (!world) {
    return false;
  }
  engine::core::ServiceLocator serviceLocator{};
  engine::runtime::bind_scripting_runtime(world.get(), serviceLocator);

  engine::scripting::set_instruction_limit(10000);

  const char *code = "-- Infinite loop — sandbox must terminate this.\n"
                     "while true do end\n";

  if (!write_script(code)) {
    return false;
  }

  // load_script should return false because pcall catches the hook error.
  bool loadOk = engine::scripting::load_script(kTempScript);
  remove_script();

  engine::scripting::set_instruction_limit(1000000);
  engine::scripting::shutdown_scripting();

  // The script should fail (infinite loop terminated).
  return !loadOk;
}

// -----------------------------------------------------------------------
// 3a. An instruction limit of 0 is no limit
// -----------------------------------------------------------------------
bool test_no_instruction_limit() noexcept {
  engine::scripting::initialize_scripting();
  auto world = std::unique_ptr<engine::runtime::World>(
      new (std::nothrow) engine::runtime::World());
  if (!world) {
    return false;
  }
  engine::core::ServiceLocator serviceLocator{};
  engine::runtime::bind_scripting_runtime(world.get(), serviceLocator);

  // More turns than the default limit has instructions.
  const char *code = "local x = 0\n"
                     "for i = 1, 2000000 do x = x + 1 end\n"
                     "assert(x == 2000000)\n";
  if (!write_script(code)) {
    return false;
  }

  engine::scripting::set_instruction_limit(
      engine::scripting::kDefaultInstructionLimit);
  const bool stopped = !engine::scripting::load_script(kTempScript);
  engine::scripting::set_instruction_limit(0);
  const bool ended = engine::scripting::load_script(kTempScript);
  remove_script();

  engine::scripting::set_instruction_limit(
      engine::scripting::kDefaultInstructionLimit);
  engine::scripting::shutdown_scripting();
  return stopped && ended;
}

// -----------------------------------------------------------------------
// 3b. Coroutine threads share the per-frame instruction limit (hooks are
//     per-thread in Lua 5.4, so each resume must re-arm them; issue #84
//     contract migration: exhaustion latches until the next frame refill)
// -----------------------------------------------------------------------
bool test_coroutine_instruction_limit() noexcept {
  engine::scripting::initialize_scripting();
  auto world = std::unique_ptr<engine::runtime::World>(
      new (std::nothrow) engine::runtime::World());
  if (!world) {
    return false;
  }
  engine::core::ServiceLocator serviceLocator{};
  engine::runtime::bind_scripting_runtime(world.get(), serviceLocator);

  engine::scripting::set_instruction_limit(10000);

  // A runaway coroutine body must be terminated on its first resume without
  // hanging; under the migrated contract the exhausted frame budget also
  // stops the outer script (old: a per-resume refill let it continue), so
  // the load itself reports failure.
  const char *runaway = "started = true\n"
                        "engine.start_coroutine(function()\n"
                        "  while true do end\n"
                        "end)\n";

  if (!write_script(runaway)) {
    return false;
  }
  bool result = !engine::scripting::load_script(kTempScript);
  remove_script();

  // The runaway exhausted this frame's budget; a frame boundary refills it
  // so the next coroutine can start (the migrated one-budget-per-frame
  // contract; the old per-resume budget needed no refill here).
  engine::tests::publish_frame_index(1U);

  const char *yielding = "resumed_id = engine.start_coroutine(function()\n"
                         "  engine.wait(0)\n"
                         "  while true do end\n"
                         "end)\n"
                         "if resumed_id == nil then\n"
                         "  error('yielding coroutine failed to start')\n"
                         "end\n";

  if (!write_script(yielding)) {
    return false;
  }
  result = engine::scripting::load_script(kTempScript) && result;
  remove_script();

  // The second coroutine yields, then loops forever on its scheduler
  // resume: tick_coroutines must terminate it and return.
  engine::tests::publish_frame_index(2U);
  engine::tests::publish_frame_time(1.0F, 1.0F);
  engine::scripting::tick_coroutines();

  engine::scripting::set_instruction_limit(1000000);
  engine::scripting::shutdown_scripting();
  return result;
}

// -----------------------------------------------------------------------
// 3b2. A raw coroutine.create thread created before an instruction limit
//      is configured, then resumed after, still shares the per-frame
//      budget (issue #115b). Lua's lua_newthread already copies hook
//      state from the creating thread, so a coroutine created under an
//      ACTIVE hook is not the gap; the gap is one created while
//      instruction accounting is off (limit 0 => no LUA_MASKCOUNT), whose
//      inherited no-hook state nothing ever refreshes on a later resume
//      unless resume itself re-arms it. The loop is bounded (not
//      infinite) so this test terminates deterministically either way.
// -----------------------------------------------------------------------
bool test_raw_coroutine_instruction_limit() noexcept {
  engine::scripting::initialize_scripting();
  auto world = std::unique_ptr<engine::runtime::World>(
      new (std::nothrow) engine::runtime::World());
  if (!world) {
    return false;
  }
  engine::core::ServiceLocator serviceLocator{};
  engine::runtime::bind_scripting_runtime(world.get(), serviceLocator);

  engine::scripting::set_instruction_limit(0); // unlimited: no count hook yet

  const char *setup = "co = coroutine.create(function()\n"
                      "  local x = 0\n"
                      "  for i = 1, 5000000 do x = x + 1 end\n"
                      "  return x\n"
                      "end)\n";
  if (!write_script(setup) || !engine::scripting::load_script(kTempScript)) {
    remove_script();
    engine::scripting::shutdown_scripting();
    return false;
  }
  remove_script();

  // Instruction accounting turns on only now, after the thread already
  // exists.
  engine::scripting::set_instruction_limit(10000);

  const char *resume = "coroutine.resume(co)\n";
  if (!write_script(resume)) {
    engine::scripting::shutdown_scripting();
    return false;
  }
  bool loadOk = engine::scripting::load_script(kTempScript);
  remove_script();

  engine::scripting::set_instruction_limit(1000000);
  engine::scripting::shutdown_scripting();
  return !loadOk;
}

// -----------------------------------------------------------------------
// 3b3. Same staleness gap for coroutine.wrap (issue #115b): wrap hides its
//      underlying thread inside the closure it returns, so it is rebuilt
//      on top of the hooked create/resume rather than hooked directly.
// -----------------------------------------------------------------------
bool test_coroutine_wrap_instruction_limit() noexcept {
  engine::scripting::initialize_scripting();
  auto world = std::unique_ptr<engine::runtime::World>(
      new (std::nothrow) engine::runtime::World());
  if (!world) {
    return false;
  }
  engine::core::ServiceLocator serviceLocator{};
  engine::runtime::bind_scripting_runtime(world.get(), serviceLocator);

  engine::scripting::set_instruction_limit(0); // unlimited: no count hook yet

  const char *setup = "resumer = coroutine.wrap(function()\n"
                      "  local x = 0\n"
                      "  for i = 1, 5000000 do x = x + 1 end\n"
                      "  return x\n"
                      "end)\n";
  if (!write_script(setup) || !engine::scripting::load_script(kTempScript)) {
    remove_script();
    engine::scripting::shutdown_scripting();
    return false;
  }
  remove_script();

  engine::scripting::set_instruction_limit(10000);

  const char *resume = "pcall(resumer)\n";
  if (!write_script(resume)) {
    engine::scripting::shutdown_scripting();
    return false;
  }
  bool loadOk = engine::scripting::load_script(kTempScript);
  remove_script();

  engine::scripting::set_instruction_limit(1000000);
  engine::scripting::shutdown_scripting();
  return !loadOk;
}

// -----------------------------------------------------------------------
// 3c. One instruction budget per frame, shared across all coroutines
//     (issue #84): per-resume refills would let N coroutines burn
//     N x limit instructions per frame
// -----------------------------------------------------------------------
bool test_coroutine_budget_shared_per_frame() noexcept {
  engine::scripting::initialize_scripting();
  auto world = std::unique_ptr<engine::runtime::World>(
      new (std::nothrow) engine::runtime::World());
  if (!world) {
    return false;
  }
  engine::core::ServiceLocator serviceLocator{};
  engine::runtime::bind_scripting_runtime(world.get(), serviceLocator);

  engine::scripting::set_instruction_limit(20000);

  const char *code = "completed = 0\n"
                     "for i = 1, 5 do\n"
                     "  engine.start_coroutine(function()\n"
                     "    engine.wait(0)\n"
                     "    local x = 0\n"
                     "    for j = 1, 3000 do x = x + 1 end\n"
                     "    completed = completed + 1\n"
                     "  end)\n"
                     "end\n"
                     "function check_shared()\n"
                     "  if completed >= 5 then\n"
                     "    error('per-resume budgets: all coroutines ran')\n"
                     "  end\n"
                     "  if completed < 1 then\n"
                     "    error('no coroutine ran inside the frame budget')\n"
                     "  end\n"
                     "end\n";

  if (!write_script(code)) {
    return false;
  }
  bool result = engine::scripting::load_script(kTempScript);
  remove_script();

  engine::tests::publish_frame_index(1U);
  engine::tests::publish_frame_time(1.0F, 1.0F);
  engine::scripting::tick_coroutines();

  engine::tests::publish_frame_index(2U);
  result = engine::scripting::call_script_function("check_shared") && result;

  engine::scripting::set_instruction_limit(1000000);
  engine::scripting::shutdown_scripting();
  return result;
}

// -----------------------------------------------------------------------
// 4. Memory limit: huge allocation fails
// -----------------------------------------------------------------------
bool test_memory_limit() noexcept {
  engine::scripting::initialize_scripting();
  auto world = std::unique_ptr<engine::runtime::World>(
      new (std::nothrow) engine::runtime::World());
  if (!world) {
    return false;
  }
  engine::core::ServiceLocator serviceLocator{};
  engine::runtime::bind_scripting_runtime(world.get(), serviceLocator);

  // Set a small memory limit (256KB).
  engine::scripting::set_memory_limit(256U * 1024U);

  const char *code = "-- Try to allocate a lot of memory.\n"
                     "local ok, err = pcall(function()\n"
                     "  local t = {}\n"
                     "  for i = 1, 1000000 do\n"
                     "    t[i] = string.rep('x', 1024)\n"
                     "  end\n"
                     "end)\n"
                     "if ok then\n"
                     "  error('memory limit should have triggered')\n"
                     "end\n";

  if (!write_script(code)) {
    return false;
  }

  bool result = engine::scripting::load_script(kTempScript);
  remove_script();

  engine::scripting::set_memory_limit(64U * 1024U * 1024U);
  engine::scripting::shutdown_scripting();
  return result;
}

// -----------------------------------------------------------------------
// 4b. S-4: a memory cap set AFTER initialize_scripting, on a VM made
//     without one, must hold on the live state
// -----------------------------------------------------------------------
bool test_memory_limit_enabled_post_init() noexcept {
  engine::scripting::set_memory_limit(0U);
  engine::scripting::initialize_scripting();
  auto world = std::unique_ptr<engine::runtime::World>(
      new (std::nothrow) engine::runtime::World());
  if (!world) {
    return false;
  }
  engine::core::ServiceLocator serviceLocator{};
  engine::runtime::bind_scripting_runtime(world.get(), serviceLocator);

  engine::scripting::set_memory_limit(256U * 1024U);

  const char *code = "local ok, err = pcall(function()\n"
                     "  local t = {}\n"
                     "  for i = 1, 1000000 do\n"
                     "    t[i] = string.rep('x', 1024)\n"
                     "  end\n"
                     "end)\n"
                     "if ok then\n"
                     "  error('memory limit should have triggered')\n"
                     "end\n";

  if (!write_script(code)) {
    return false;
  }

  bool result = engine::scripting::load_script(kTempScript);
  remove_script();

  engine::scripting::set_memory_limit(64U * 1024U * 1024U);
  engine::scripting::shutdown_scripting();
  return result;
}

// -----------------------------------------------------------------------
// 4c. S-4: allocator accounting is seeded from the live state's real size
//     when installed and cleared by shutdown, so a re-initialized session
//     starts from a clean, accurate baseline
// -----------------------------------------------------------------------
bool test_memory_accounting_lifecycle() noexcept {
  engine::scripting::initialize_scripting();
  auto world = std::unique_ptr<engine::runtime::World>(
      new (std::nothrow) engine::runtime::World());
  if (!world) {
    return false;
  }
  engine::core::ServiceLocator serviceLocator{};
  engine::runtime::bind_scripting_runtime(world.get(), serviceLocator);

  const std::size_t baseline = engine::scripting::get_memory_used();
  bool result = baseline > 0U;

  const char *code = "lifecycle_marker = string.rep('y', 4096)\n";
  result = result && write_script(code) &&
           engine::scripting::load_script(kTempScript);
  remove_script();
  result = result && (engine::scripting::get_memory_used() > baseline);

  engine::scripting::shutdown_scripting();
  result = result && (engine::scripting::get_memory_used() == 0U);

  engine::scripting::initialize_scripting();
  const std::size_t rebaseline = engine::scripting::get_memory_used();
  result = result && (rebaseline > 0U);
  const char *again = "lifecycle_marker2 = string.rep('z', 4096)\n";
  result = result && write_script(again) &&
           engine::scripting::load_script(kTempScript);
  remove_script();
  engine::scripting::shutdown_scripting();
  return result;
}

// -----------------------------------------------------------------------
// 5. debug library is NOT available
// -----------------------------------------------------------------------
bool test_debug_blocked() noexcept {
  engine::scripting::initialize_scripting();
  auto world = std::unique_ptr<engine::runtime::World>(
      new (std::nothrow) engine::runtime::World());
  if (!world) {
    return false;
  }
  engine::core::ServiceLocator serviceLocator{};
  engine::runtime::bind_scripting_runtime(world.get(), serviceLocator);

  const char *code = "local ok, err = pcall(function()\n"
                     "  debug.getinfo(1)\n"
                     "end)\n"
                     "if ok then\n"
                     "  error('debug should not be available')\n"
                     "end\n";

  if (!write_script(code)) {
    return false;
  }

  bool result = engine::scripting::load_script(kTempScript);
  remove_script();
  engine::scripting::shutdown_scripting();
  return result;
}

// -----------------------------------------------------------------------
// 6. dofile/loadfile are absent and load is text-only (issue #409): the
//    base library's file loaders open OS paths outside the VFS jail and
//    load's default mode accepts bytecode, which Lua's undumper does not
//    validate. The remaining load still runs text chunks with and without
//    an explicit env, and rejects string.dump output under every mode.
// -----------------------------------------------------------------------
bool test_file_loaders_removed_and_load_text_only() noexcept {
  engine::scripting::initialize_scripting();
  auto world = std::unique_ptr<engine::runtime::World>(
      new (std::nothrow) engine::runtime::World());
  if (!world) {
    return false;
  }
  engine::core::ServiceLocator serviceLocator{};
  engine::runtime::bind_scripting_runtime(world.get(), serviceLocator);

  const char *code =
      "assert(dofile == nil, 'dofile must not be available')\n"
      "assert(loadfile == nil, 'loadfile must not be available')\n"
      "assert(type(load) == 'function', 'load missing')\n"
      "-- Text chunks still load: global env by default, explicit env when\n"
      "-- given, and results plus errors pass through unchanged.\n"
      "assert(load('return math.sqrt(16)')() == 4, 'text chunk broken')\n"
      "assert(load('return x', 'envchunk', 't', {x = 5})() == 5,\n"
      "       'explicit env ignored')\n"
      "local none, err = load('return +', 'badchunk')\n"
      "assert(none == nil and type(err) == 'string', 'syntax error lost')\n"
      "-- Bytecode is refused whatever mode the caller names.\n"
      "local dumped = string.dump(function() return 2 end)\n"
      "for _, mode in ipairs({false, 'b', 'bt', 't'}) do\n"
      "  local fn, why\n"
      "  if mode then fn, why = load(dumped, 'dumped', mode)\n"
      "  else fn, why = load(dumped, 'dumped') end\n"
      "  assert(fn == nil, 'bytecode accepted under mode ' .. tostring(mode))\n"
      "  assert(string.find(why, 'binary', 1, true), 'unexpected: ' .. why)\n"
      "end\n"
      "-- A reader-function chunk is subject to the same mode.\n"
      "local served = false\n"
      "local fn2 = load(function()\n"
      "  if served then return nil end\n"
      "  served = true\n"
      "  return dumped\n"
      "end)\n"
      "assert(fn2 == nil, 'reader bytecode accepted')\n";

  if (!write_script(code)) {
    return false;
  }
  bool result = engine::scripting::load_script(kTempScript);
  remove_script();
  engine::scripting::shutdown_scripting();
  return result;
}

// -----------------------------------------------------------------------
// 7. A script file holding valid Lua 5.4 bytecode is refused by the
//    engine's own chunk loader (issue #409): the file must fail to load and
//    must not run. The bytes are the dump of `bytecode_marker = 1` under
//    the engine's pinned Lua (64-bit little-endian layout, which every CI
//    lane shares); an unreadable dump would also fail, so the marker global
//    is the proof the chunk never executed.
// -----------------------------------------------------------------------
bool test_bytecode_script_file_refused() noexcept {
  static const unsigned char kBytecode[] = {
      0x1b, 0x4c, 0x75, 0x61, 0x54, 0x00, 0x19, 0x93, 0x0d, 0x0a, 0x1a,
      0x0a, 0x04, 0x08, 0x08, 0x78, 0x56, 0x00, 0x00, 0x00, 0x00, 0x00,
      0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x28, 0x77, 0x40, 0x01, 0x80,
      0x80, 0x80, 0x00, 0x01, 0x02, 0x83, 0x51, 0x00, 0x00, 0x00, 0x0f,
      0x80, 0x00, 0x01, 0x46, 0x00, 0x01, 0x01, 0x82, 0x04, 0x90, 0x62,
      0x79, 0x74, 0x65, 0x63, 0x6f, 0x64, 0x65, 0x5f, 0x6d, 0x61, 0x72,
      0x6b, 0x65, 0x72, 0x03, 0x01, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00,
      0x00, 0x81, 0x01, 0x00, 0x00, 0x80, 0x80, 0x80, 0x80, 0x80};

  engine::scripting::initialize_scripting();
  auto world = std::unique_ptr<engine::runtime::World>(
      new (std::nothrow) engine::runtime::World());
  if (!world) {
    return false;
  }
  engine::core::ServiceLocator serviceLocator{};
  engine::runtime::bind_scripting_runtime(world.get(), serviceLocator);

  {
    FILE *f = nullptr;
#ifdef _WIN32
    if (fopen_s(&f, kTempScript, "wb") != 0 || f == nullptr) {
      engine::scripting::shutdown_scripting();
      return false;
    }
#else
    f = std::fopen(kTempScript, "wb");
    if (f == nullptr) {
      engine::scripting::shutdown_scripting();
      return false;
    }
#endif
    const bool wrote =
        std::fwrite(kBytecode, 1U, sizeof(kBytecode), f) == sizeof(kBytecode);
    std::fclose(f);
    if (!wrote) {
      remove_script();
      engine::scripting::shutdown_scripting();
      return false;
    }
  }

  const bool refused = !engine::scripting::load_script(kTempScript);
  remove_script();

  // The chunk must not have executed: its only effect is the marker global.
  const char *probe = "assert(bytecode_marker == nil, 'bytecode chunk ran')\n";
  const bool markerAbsent =
      write_script(probe) && engine::scripting::load_script(kTempScript);
  remove_script();

  // A text script still loads through the same loader afterwards.
  const char *text = "text_marker = 1\n";
  const bool textLoads =
      write_script(text) && engine::scripting::load_script(kTempScript);
  remove_script();

  engine::scripting::shutdown_scripting();
  return refused && markerAbsent && textLoads;
}

// -----------------------------------------------------------------------
// The console spawn command takes a path from whoever types it and hands
// it to the prefab loader: it keeps to the same VFS jail as every script
// path, so an absolute path to a real prefab spawns nothing, while the
// same prefab by its relative path still spawns.
// -----------------------------------------------------------------------
bool test_console_spawn_path_jailed() noexcept {
  static const char *kPrefab = "sandbox_spawn_jail.prefab";
  if (!engine::core::initialize_console()) {
    return false;
  }
  engine::scripting::initialize_scripting();
  auto world = std::unique_ptr<engine::runtime::World>(
      new (std::nothrow) engine::runtime::World());
  if (!world) {
    engine::scripting::shutdown_scripting();
    engine::core::shutdown_console();
    return false;
  }
  engine::core::ServiceLocator serviceLocator{};
  engine::runtime::bind_scripting_runtime(world.get(), serviceLocator);

  const engine::runtime::Entity source = world->create_scene_object();
  std::error_code error;
  const std::filesystem::path absolute =
      std::filesystem::absolute(kPrefab, error);
  const bool saved = (source != engine::runtime::kInvalidEntity) && !error &&
                     engine::runtime::save_prefab(*world, source, kPrefab) &&
                     world->destroy_entity(source);
  const std::size_t before = world->alive_entity_count();

  char outside[512] = {};
  std::snprintf(outside, sizeof(outside), "spawn %s",
                absolute.generic_string().c_str());
  const bool refused = saved && engine::core::console_execute(outside) &&
                       (world->alive_entity_count() == before);

  char inside[128] = {};
  std::snprintf(inside, sizeof(inside), "spawn %s", kPrefab);
  const bool spawned = saved && engine::core::console_execute(inside) &&
                       (world->alive_entity_count() == before + 1U);

  // spawn changes the World outside any editor command, so it registers
  // as a world command, which the editor runs only in Play (#1091).
  const bool markedWorldCommand =
      engine::core::console_line_changes_world(inside);

  std::remove(kPrefab);
  engine::scripting::shutdown_scripting();
  engine::core::shutdown_console();
  return refused && spawned && markedWorldCommand;
}

// -----------------------------------------------------------------------
// spawn <prefab> x y z places the instance and changes nothing else: the
// prefab keeps its authored rotation and scale. It used to replace the
// whole transform, so every spawned prefab lost both. Coordinates that
// are not exactly three finite numbers refuse the command, and nothing
// spawns; atof had turned a typo into 0 and still reported success.
// -----------------------------------------------------------------------
bool test_console_spawn_places_only_the_position() noexcept {
  static const char *kPrefab = "sandbox_spawn_place.prefab";
  if (!engine::core::initialize_console()) {
    return false;
  }
  engine::scripting::initialize_scripting();
  auto world = std::unique_ptr<engine::runtime::World>(
      new (std::nothrow) engine::runtime::World());
  if (!world) {
    engine::scripting::shutdown_scripting();
    engine::core::shutdown_console();
    return false;
  }
  engine::core::ServiceLocator serviceLocator{};
  engine::runtime::bind_scripting_runtime(world.get(), serviceLocator);

  // Authored at (9, 9, 9), scale 2, turned 90 degrees about +Y.
  engine::runtime::Transform authored{};
  authored.position = engine::math::Vec3(9.0F, 9.0F, 9.0F);
  authored.scale = engine::math::Vec3(2.0F, 2.0F, 2.0F);
  authored.rotation = engine::math::Quat(0.0F, 0.70710677F, 0.0F, 0.70710677F);
  const engine::runtime::Entity source = world->create_scene_object(authored);
  const bool saved = (source != engine::runtime::kInvalidEntity) &&
                     engine::runtime::save_prefab(*world, source, kPrefab) &&
                     world->destroy_entity(source);

  const std::size_t before = world->alive_entity_count();
  char line[128] = {};
  std::snprintf(line, sizeof(line), "spawn %s 1 2 3", kPrefab);
  const bool ran = saved && engine::core::console_execute(line) &&
                   (world->alive_entity_count() == before + 1U);
  bool placed = false;
  world->for_each_alive([&](engine::runtime::Entity entity) noexcept {
    engine::runtime::Transform t{};
    if (world->get_transform(entity, &t)) {
      placed = (t.position.x == 1.0F) && (t.position.y == 2.0F) &&
               (t.position.z == 3.0F) && (t.scale.x == 2.0F) &&
               (t.scale.y == 2.0F) && (t.scale.z == 2.0F) &&
               (t.rotation.x == authored.rotation.x) &&
               (t.rotation.y == authored.rotation.y) &&
               (t.rotation.z == authored.rotation.z) &&
               (t.rotation.w == authored.rotation.w);
    }
  });
  if (!placed) {
    std::fprintf(stderr, "spawn x y z did not keep the prefab's rotation "
                         "and scale\n");
  }

  // Each of these is refused before anything spawns.
  const char *const refusedArgs[] = {"1 2",     "1 2 3 4", "a b c",
                                     "nan 0 0", "inf 0 0", "1 2 3x"};
  bool allRefused = true;
  const std::size_t afterSpawn = world->alive_entity_count();
  for (const char *args : refusedArgs) {
    std::snprintf(line, sizeof(line), "spawn %s %s", kPrefab, args);
    static_cast<void>(engine::core::console_execute(line));
    if (world->alive_entity_count() != afterSpawn) {
      std::fprintf(stderr, "spawn with '%s' was not refused\n", args);
      allRefused = false;
    }
  }

  std::remove(kPrefab);
  engine::scripting::shutdown_scripting();
  engine::core::shutdown_console();
  return ran && placed && allRefused;
}

} // namespace

/// Runs this executable or test program.
int main() {
  static_cast<void>(engine::core::initialize_logging());
  int failures = 0;

  struct TestCase {
    const char *name;
    bool (*fn)();
  };

  const TestCase tests[] = {
      {"io_blocked", test_io_blocked},
      {"safe_globals_available", test_safe_globals_available},
      {"instruction_limit", test_instruction_limit},
      {"no_instruction_limit", test_no_instruction_limit},
      {"coroutine_instruction_limit", test_coroutine_instruction_limit},
      {"raw_coroutine_instruction_limit", test_raw_coroutine_instruction_limit},
      {"coroutine_wrap_instruction_limit",
       test_coroutine_wrap_instruction_limit},
      {"coroutine_budget_shared_per_frame",
       test_coroutine_budget_shared_per_frame},
      {"memory_limit", test_memory_limit},
      {"memory_limit_enabled_post_init", test_memory_limit_enabled_post_init},
      {"memory_accounting_lifecycle", test_memory_accounting_lifecycle},
      {"debug_blocked", test_debug_blocked},
      {"file_loaders_removed_and_load_text_only",
       test_file_loaders_removed_and_load_text_only},
      {"bytecode_script_file_refused", test_bytecode_script_file_refused},
      {"console_spawn_path_jailed", test_console_spawn_path_jailed},
      {"console_spawn_places_only_the_position",
       test_console_spawn_places_only_the_position},
  };

  for (const auto &tc : tests) {
    std::printf("  sandbox_test::%s ... ", tc.name);
    if (tc.fn()) {
      std::printf("PASS\n");
    } else {
      std::printf("FAIL\n");
      ++failures;
    }
  }

  return (failures == 0) ? 0 : 1;
}
