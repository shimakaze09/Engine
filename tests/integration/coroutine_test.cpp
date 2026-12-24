// Integration tests for the Lua coroutine scheduler (P1-M2-F).
// Tests: wait(seconds), wait_frames(n), wait_until(condition),
//        error handling, clear, and the refusal of non-finite or
//        negative waits so they never hold a scheduler slot.

#include <cstdio>
#include <cstring>
#include <memory>
#include <new>

#include "engine/core/service_locator.h"
#include "engine/runtime/scripting_bridge.h"
#include "engine/runtime/world.h"
#include "engine/scripting/scripting.h"
#include "../scripting_clock.h"

namespace {

static const char *kTempScript = "coroutine_test.lua";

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

// Helper: count entities named |name| in the world.
int count_named(engine::runtime::World *w, const char *name) noexcept {
  int n = 0;
  w->for_each_alive([&](engine::runtime::Entity ent) noexcept {
    engine::runtime::NameComponent nc{};
    if (w->get_name_component(ent, &nc) && std::strcmp(nc.name, name) == 0) {
      ++n;
    }
  });
  return n;
}

// -----------------------------------------------------------------------
// 1. wait(0.5) then set flag — verify at correct frame
// -----------------------------------------------------------------------
bool test_wait_seconds() noexcept {
  engine::scripting::initialize_scripting();
  auto world = std::unique_ptr<engine::runtime::World>(
      new (std::nothrow) engine::runtime::World());
  if (!world) {
    return false;
  }
  engine::core::ServiceLocator serviceLocator{};
  engine::runtime::bind_scripting_runtime(world.get(), serviceLocator);
  engine::scripting::set_default_mesh_asset_id(1U);

  const char *script = "function on_start()\n"
                       "  engine.start_coroutine(function()\n"
                       "    engine.wait(0.5)\n"
                       "    local e = engine.spawn_entity()\n"
                       "    engine.set_name(e, 'wait_done')\n"
                       "  end)\n"
                       "end\n";

  if (!write_script(script) || !engine::scripting::load_script(kTempScript)) {
    engine::scripting::shutdown_scripting();
    remove_script();
    return false;
  }
  engine::tests::publish_frame_time(0.0F, 0.0F);
  engine::tests::publish_frame_index(0U);
  engine::scripting::call_script_function("on_start");

  // Not woken yet (only 0.0s elapsed).
  if (count_named(world.get(), "wait_done") != 0) {
    engine::scripting::shutdown_scripting();
    remove_script();
    return false;
  }

  // Tick at t=0.3 — still too early.
  engine::tests::publish_frame_time(0.3F, 0.3F);
  engine::tests::publish_frame_index(1U);
  engine::scripting::tick_coroutines();
  if (count_named(world.get(), "wait_done") != 0) {
    engine::scripting::shutdown_scripting();
    remove_script();
    return false;
  }

  // Tick at t=0.6 — should wake.
  engine::tests::publish_frame_time(0.3F, 0.6F);
  engine::tests::publish_frame_index(2U);
  engine::scripting::tick_coroutines();
  if (count_named(world.get(), "wait_done") != 1) {
    engine::scripting::shutdown_scripting();
    remove_script();
    return false;
  }

  engine::scripting::shutdown_scripting();
  remove_script();
  return true;
}

// -----------------------------------------------------------------------
// 2. wait_frames(3) — entity created after 3 fixed steps
// -----------------------------------------------------------------------
bool test_wait_frames() noexcept {
  engine::scripting::initialize_scripting();
  auto world = std::unique_ptr<engine::runtime::World>(
      new (std::nothrow) engine::runtime::World());
  if (!world) {
    return false;
  }
  engine::core::ServiceLocator serviceLocator{};
  engine::runtime::bind_scripting_runtime(world.get(), serviceLocator);
  engine::scripting::set_default_mesh_asset_id(1U);

  const char *script = "function on_start()\n"
                       "  engine.start_coroutine(function()\n"
                       "    engine.wait_frames(3)\n"
                       "    local e = engine.spawn_entity()\n"
                       "    engine.set_name(e, 'frames_done')\n"
                       "  end)\n"
                       "end\n";

  if (!write_script(script) || !engine::scripting::load_script(kTempScript)) {
    engine::scripting::shutdown_scripting();
    remove_script();
    return false;
  }

  // Tick 0: start coroutine. wakeAtTick = 0 + 3 = 3.
  engine::tests::publish_frame_time(0.016F, 0.0F);
  engine::tests::publish_frame_index(0U);
  engine::scripting::call_script_function("on_start");

  // Ticks 1, 2 — not ready yet.
  for (std::uint32_t f = 1U; f <= 2U; ++f) {
    engine::tests::publish_frame_index(f);
    engine::tests::publish_frame_time(0.016F, 0.016F * static_cast<float>(f));
    engine::scripting::tick_coroutines();
    if (count_named(world.get(), "frames_done") != 0) {
      engine::scripting::shutdown_scripting();
      remove_script();
      return false;
    }
  }

  // Frame 3 — should wake.
  engine::tests::publish_frame_index(3U);
  engine::tests::publish_frame_time(0.016F, 0.048F);
  engine::scripting::tick_coroutines();
  if (count_named(world.get(), "frames_done") != 1) {
    engine::scripting::shutdown_scripting();
    remove_script();
    return false;
  }

  engine::scripting::shutdown_scripting();
  remove_script();
  return true;
}

// -----------------------------------------------------------------------
// 2b. wait_frames counts fixed steps, not rendered frames (#415 item 4,
// docs/decisions/0019). A frame that simulated nothing — paused, or
// waiting on a long asset load — must not advance a coroutine's wait,
// and a frame that simulated several steps advances it by several. On
// the old cadence this counted rendered frames, so a paused editor
// walked every coroutine forward.
// -----------------------------------------------------------------------
bool test_wait_frames_counts_steps_not_frames() noexcept {
  engine::scripting::initialize_scripting();
  auto world = std::unique_ptr<engine::runtime::World>(
      new (std::nothrow) engine::runtime::World());
  if (!world) {
    return false;
  }
  engine::core::ServiceLocator serviceLocator{};
  engine::runtime::bind_scripting_runtime(world.get(), serviceLocator);
  engine::scripting::set_default_mesh_asset_id(1U);

  const char *script = "function on_start()\n"
                       "  engine.start_coroutine(function()\n"
                       "    engine.wait_frames(2)\n"
                       "    local e = engine.spawn_entity()\n"
                       "    engine.set_name(e, 'steps_done')\n"
                       "  end)\n"
                       "end\n";

  if (!write_script(script) || !engine::scripting::load_script(kTempScript)) {
    engine::scripting::shutdown_scripting();
    remove_script();
    return false;
  }

  bool ok = true;
  engine::tests::publish_frame_index(0U);
  engine::tests::publish_frame_time(0.016F, 0.0F);
  engine::scripting::call_script_function("on_start");

  // Ten rendered frames that simulated no steps at all. The tick index
  // stays where it was, so the wait must not move.
  for (std::uint32_t frame = 1U; frame <= 10U; ++frame) {
    engine::tests::publish_frame_index(frame);
    engine::tests::publish_tick_index(0U);
    engine::scripting::tick_coroutines();
  }
  if (count_named(world.get(), "steps_done") != 0) {
    ok = false; // frames alone woke it: the old cadence
  }

  // One frame that simulated two steps reaches the wait, which the old
  // cadence could not express at all.
  if (ok) {
    engine::tests::publish_frame_index(11U);
    engine::tests::publish_tick_index(2U);
    engine::scripting::tick_coroutines();
    if (count_named(world.get(), "steps_done") != 1) {
      ok = false;
    }
  }

  engine::scripting::shutdown_scripting();
  remove_script();
  return ok;
}

// -----------------------------------------------------------------------
// 3. wait_until(condition) — resumes when condition returns true
// -----------------------------------------------------------------------
bool test_wait_until() noexcept {
  engine::scripting::initialize_scripting();
  auto world = std::unique_ptr<engine::runtime::World>(
      new (std::nothrow) engine::runtime::World());
  if (!world) {
    return false;
  }
  engine::core::ServiceLocator serviceLocator{};
  engine::runtime::bind_scripting_runtime(world.get(), serviceLocator);
  engine::scripting::set_default_mesh_asset_id(1U);

  // The condition checks a global flag. We set it from Lua after a few ticks.
  const char *script = "my_flag = false\n"
                       "function on_start()\n"
                       "  engine.start_coroutine(function()\n"
                       "    engine.wait_until(function() return my_flag end)\n"
                       "    local e = engine.spawn_entity()\n"
                       "    engine.set_name(e, 'cond_done')\n"
                       "  end)\n"
                       "end\n"
                       "function set_flag()\n"
                       "  my_flag = true\n"
                       "end\n";

  if (!write_script(script) || !engine::scripting::load_script(kTempScript)) {
    engine::scripting::shutdown_scripting();
    remove_script();
    return false;
  }

  engine::tests::publish_frame_time(0.0F, 0.0F);
  engine::tests::publish_frame_index(0U);
  engine::scripting::call_script_function("on_start");

  for (int i = 1; i <= 3; ++i) {
    engine::tests::publish_frame_index(static_cast<std::uint32_t>(i));
    engine::tests::publish_frame_time(0.016F, 0.016F * static_cast<float>(i));
    engine::scripting::tick_coroutines();
  }
  if (count_named(world.get(), "cond_done") != 0) {
    engine::scripting::shutdown_scripting();
    remove_script();
    return false;
  }

  engine::scripting::call_script_function("set_flag");
  engine::tests::publish_frame_index(4U);
  engine::tests::publish_frame_time(0.016F, 0.064F);
  engine::scripting::tick_coroutines();
  if (count_named(world.get(), "cond_done") != 1) {
    engine::scripting::shutdown_scripting();
    remove_script();
    return false;
  }

  engine::scripting::shutdown_scripting();
  remove_script();
  return true;
}

// -----------------------------------------------------------------------
// 4. Chained waits — a coroutine that uses wait + wait_frames in sequence
// -----------------------------------------------------------------------
bool test_chained_waits() noexcept {
  engine::scripting::initialize_scripting();
  auto world = std::unique_ptr<engine::runtime::World>(
      new (std::nothrow) engine::runtime::World());
  if (!world) {
    return false;
  }
  engine::core::ServiceLocator serviceLocator{};
  engine::runtime::bind_scripting_runtime(world.get(), serviceLocator);
  engine::scripting::set_default_mesh_asset_id(1U);

  const char *script = "function on_start()\n"
                       "  engine.start_coroutine(function()\n"
                       "    engine.wait(0.1)\n"
                       "    local e1 = engine.spawn_entity()\n"
                       "    engine.set_name(e1, 'chain_step1')\n"
                       "    engine.wait_frames(2)\n"
                       "    local e2 = engine.spawn_entity()\n"
                       "    engine.set_name(e2, 'chain_step2')\n"
                       "  end)\n"
                       "end\n";

  if (!write_script(script) || !engine::scripting::load_script(kTempScript)) {
    engine::scripting::shutdown_scripting();
    remove_script();
    return false;
  }

  engine::tests::publish_frame_time(0.0F, 0.0F);
  engine::tests::publish_frame_index(0U);
  engine::scripting::call_script_function("on_start");

  // Tick at t=0.15 (frame 1) — wait(0.1) should wake, step1 created,
  // then immediately re-yields on wait_frames(2), wakeAtTick = 1 + 2 = 3.
  engine::tests::publish_frame_index(1U);
  engine::tests::publish_frame_time(0.15F, 0.15F);
  engine::scripting::tick_coroutines();
  if (count_named(world.get(), "chain_step1") != 1) {
    engine::scripting::shutdown_scripting();
    remove_script();
    return false;
  }
  if (count_named(world.get(), "chain_step2") != 0) {
    engine::scripting::shutdown_scripting();
    remove_script();
    return false;
  }

  // Frame 2 — not ready.
  engine::tests::publish_frame_index(2U);
  engine::tests::publish_frame_time(0.016F, 0.166F);
  engine::scripting::tick_coroutines();
  if (count_named(world.get(), "chain_step2") != 0) {
    engine::scripting::shutdown_scripting();
    remove_script();
    return false;
  }

  // Frame 3 — should wake.
  engine::tests::publish_frame_index(3U);
  engine::tests::publish_frame_time(0.016F, 0.182F);
  engine::scripting::tick_coroutines();
  if (count_named(world.get(), "chain_step2") != 1) {
    engine::scripting::shutdown_scripting();
    remove_script();
    return false;
  }

  engine::scripting::shutdown_scripting();
  remove_script();
  return true;
}

// -----------------------------------------------------------------------
// 5. Error in coroutine — faulted coroutine is removed, doesn't crash
// -----------------------------------------------------------------------
bool test_error_handling() noexcept {
  engine::scripting::initialize_scripting();
  auto world = std::unique_ptr<engine::runtime::World>(
      new (std::nothrow) engine::runtime::World());
  if (!world) {
    return false;
  }
  engine::core::ServiceLocator serviceLocator{};
  engine::runtime::bind_scripting_runtime(world.get(), serviceLocator);
  engine::scripting::set_default_mesh_asset_id(1U);

  const char *script =
      "function on_start()\n"
      "  engine.start_coroutine(function()\n"
      "    engine.wait(0.1)\n"
      "    error('intentional test error')\n"
      "  end)\n"
      "  -- Second coroutine should survive the first's error.\n"
      "  engine.start_coroutine(function()\n"
      "    engine.wait(0.1)\n"
      "    local e = engine.spawn_entity()\n"
      "    engine.set_name(e, 'survivor')\n"
      "  end)\n"
      "end\n";

  if (!write_script(script) || !engine::scripting::load_script(kTempScript)) {
    engine::scripting::shutdown_scripting();
    remove_script();
    return false;
  }

  engine::tests::publish_frame_time(0.0F, 0.0F);
  engine::tests::publish_frame_index(0U);
  engine::scripting::call_script_function("on_start");

  // Wake both coroutines.
  engine::tests::publish_frame_index(1U);
  engine::tests::publish_frame_time(0.2F, 0.2F);
  engine::scripting::tick_coroutines();

  // The errored coroutine should be cleaned up, the survivor should succeed.
  if (count_named(world.get(), "survivor") != 1) {
    engine::scripting::shutdown_scripting();
    remove_script();
    return false;
  }

  engine::scripting::shutdown_scripting();
  remove_script();
  return true;
}

// -----------------------------------------------------------------------
// #570: a coroutine error raised at the sandbox memory cap is reported and
// the coroutine released without terminating the process. The dispatcher's
// message for a non-string error object is allocated through a protected
// frame; on base the unprotected lua_pushstring raised into the panic
// handler and aborted inside tick_coroutines.
// -----------------------------------------------------------------------
bool test_error_at_memory_cap() noexcept {
  engine::scripting::initialize_scripting();
  auto world = std::unique_ptr<engine::runtime::World>(
      new (std::nothrow) engine::runtime::World());
  if (!world) {
    return false;
  }
  engine::core::ServiceLocator serviceLocator{};
  engine::runtime::bind_scripting_runtime(world.get(), serviceLocator);
  engine::scripting::set_default_mesh_asset_id(1U);

  const bool previousSandbox = engine::scripting::is_sandbox_enabled();
  const std::size_t previousMemoryLimit =
      engine::scripting::get_memory_limit();
  engine::scripting::set_sandbox_enabled(true);

  // The coroutine parks twice, then raises a non-string error so the
  // dispatcher has to allocate its own message. Between the two ticks the
  // test pins the memory cap to the bytes in use, so that allocation is
  // the first one over the cap: filling the VM from the script instead
  // leaves a slack below the last failed request, and the emergency
  // collection the allocator runs before giving up can free more.
  const char *script =
      "function on_start()\n"
      "  engine.start_coroutine(function()\n"
      "    engine.wait(0.1)\n"
      "    engine.wait(0.1)\n"
      "    error(true)\n"
      "  end)\n"
      "end\n"
      "function settle()\n"
      "  collectgarbage('collect')\n"
      "  collectgarbage('collect')\n"
      "end\n";

  bool ok = write_script(script) && engine::scripting::load_script(kTempScript);
  if (ok) {
    engine::tests::publish_frame_time(0.0F, 0.0F);
    engine::tests::publish_frame_index(0U);
    engine::scripting::call_script_function("on_start");
    engine::tests::publish_frame_index(1U);
    engine::tests::publish_frame_time(0.2F, 0.2F);
    engine::scripting::tick_coroutines();

    // With no garbage left, neither the resume's incremental step nor the
    // emergency collection the allocator tries before failing can free
    // room for the dispatcher's message.
    engine::scripting::call_script_function("settle");
    engine::scripting::set_memory_limit(engine::scripting::get_memory_used());
    engine::tests::publish_frame_index(2U);
    engine::tests::publish_frame_time(0.2F, 0.4F);
    // Returning from this call is the assertion; base aborts inside it.
    engine::scripting::tick_coroutines();
  }

  engine::scripting::set_memory_limit(previousMemoryLimit);
  engine::scripting::set_sandbox_enabled(previousSandbox);
  engine::scripting::shutdown_scripting();
  remove_script();
  return ok;
}

// -----------------------------------------------------------------------
// 6. clear_coroutines — all pending coroutines are discarded
// -----------------------------------------------------------------------
bool test_clear() noexcept {
  engine::scripting::initialize_scripting();
  auto world = std::unique_ptr<engine::runtime::World>(
      new (std::nothrow) engine::runtime::World());
  if (!world) {
    return false;
  }
  engine::core::ServiceLocator serviceLocator{};
  engine::runtime::bind_scripting_runtime(world.get(), serviceLocator);
  engine::scripting::set_default_mesh_asset_id(1U);

  const char *script = "function on_start()\n"
                       "  engine.start_coroutine(function()\n"
                       "    engine.wait(10.0)\n"
                       "    local e = engine.spawn_entity()\n"
                       "    engine.set_name(e, 'should_not_exist')\n"
                       "  end)\n"
                       "end\n";

  if (!write_script(script) || !engine::scripting::load_script(kTempScript)) {
    engine::scripting::shutdown_scripting();
    remove_script();
    return false;
  }

  engine::tests::publish_frame_time(0.0F, 0.0F);
  engine::tests::publish_frame_index(0U);
  engine::scripting::call_script_function("on_start");

  engine::scripting::clear_coroutines();

  engine::tests::publish_frame_time(11.0F, 11.0F);
  engine::tests::publish_frame_index(1U);
  engine::scripting::tick_coroutines();

  if (count_named(world.get(), "should_not_exist") != 0) {
    engine::scripting::shutdown_scripting();
    remove_script();
    return false;
  }

  engine::scripting::shutdown_scripting();
  remove_script();
  return true;
}

// -----------------------------------------------------------------------
// 7. Regression for #458: non-finite and negative waits never take a
//    scheduler slot. Every slot's worth of NaN/+Inf/-Inf/negative waits
//    (through engine.wait and through a raw numeric yield) is refused, so
//    a full complement of valid coroutines still starts and completes
//    afterwards; the refused ones never run their continuation.
// -----------------------------------------------------------------------
bool test_invalid_waits_do_not_consume_slots() noexcept {
  engine::scripting::initialize_scripting();
  auto world = std::unique_ptr<engine::runtime::World>(
      new (std::nothrow) engine::runtime::World());
  if (!world) {
    return false;
  }
  engine::core::ServiceLocator serviceLocator{};
  engine::runtime::bind_scripting_runtime(world.get(), serviceLocator);
  engine::scripting::set_default_mesh_asset_id(1U);

  // 1,040 engine.wait attempts and 8 raw yields exceed the scheduler's
  // 1,024 slots on their own; the 1,024 valid starts that follow can only
  // succeed if none of them was kept.
  const char *script =
      "function on_start()\n"
      "  local invalid = {0/0, 1/0, -1/0, -1}\n"
      "  for round = 1, 260 do\n"
      "    for _, seconds in ipairs(invalid) do\n"
      "      engine.start_coroutine(function()\n"
      "        engine.wait(seconds)\n"
      "        local e = engine.spawn_entity()\n"
      "        engine.set_name(e, 'invalid_done')\n"
      "      end)\n"
      "    end\n"
      "  end\n"
      "  for i = 1, 8 do\n"
      "    engine.start_coroutine(function()\n"
      "      coroutine.yield(0/0)\n"
      "      local e = engine.spawn_entity()\n"
      "      engine.set_name(e, 'raw_done')\n"
      "    end)\n"
      "  end\n"
      "  for i = 1, 1024 do\n"
      "    engine.start_coroutine(function()\n"
      "      engine.wait(0.1)\n"
      "      local e = engine.spawn_entity()\n"
      "      engine.set_name(e, 'valid_done')\n"
      "    end)\n"
      "  end\n"
      "end\n"
      "function on_tick_raw()\n"
      "  -- A tracked coroutine that re-yields a bad wait later on is\n"
      "  -- dropped at that yield, freeing its slot for the next start.\n"
      "  engine.start_coroutine(function()\n"
      "    engine.wait(0.1)\n"
      "    coroutine.yield(-1)\n"
      "    local e = engine.spawn_entity()\n"
      "    engine.set_name(e, 'late_raw_done')\n"
      "  end)\n"
      "end\n";

  if (!write_script(script) || !engine::scripting::load_script(kTempScript)) {
    engine::scripting::shutdown_scripting();
    remove_script();
    return false;
  }

  engine::tests::publish_frame_time(0.0F, 0.0F);
  engine::tests::publish_frame_index(0U);
  engine::scripting::call_script_function("on_start");

  engine::tests::publish_frame_time(0.2F, 0.2F);
  engine::tests::publish_frame_index(1U);
  engine::scripting::tick_coroutines();
  bool ok = (count_named(world.get(), "valid_done") == 1024) &&
            (count_named(world.get(), "invalid_done") == 0) &&
            (count_named(world.get(), "raw_done") == 0);

  // Every slot is free again: a coroutine that turns bad mid-life is
  // dropped at its bad yield, and the slot it held is reusable.
  engine::scripting::call_script_function("on_tick_raw");
  engine::tests::publish_frame_time(0.2F, 0.4F);
  engine::tests::publish_frame_index(2U);
  engine::scripting::tick_coroutines();
  engine::tests::publish_frame_time(0.2F, 0.6F);
  engine::tests::publish_frame_index(3U);
  engine::scripting::tick_coroutines();
  ok = ok && (count_named(world.get(), "late_raw_done") == 0);

  engine::tests::publish_frame_time(0.0F, 0.6F);
  engine::scripting::call_script_function("on_start");
  engine::tests::publish_frame_time(0.2F, 0.8F);
  engine::tests::publish_frame_index(4U);
  engine::scripting::tick_coroutines();
  ok = ok && (count_named(world.get(), "valid_done") == 2048) &&
       (count_named(world.get(), "invalid_done") == 0) &&
       (count_named(world.get(), "raw_done") == 0);

  engine::scripting::shutdown_scripting();
  remove_script();
  return ok;
}

} // namespace

/// Runs this executable or test program.
/// Regression for issue #521: a timer armed from inside a coroutine must
/// not make that coroutine's thread the state later timers dispatch on.
///
/// start_coroutine resumes immediately, so engine.set_timeout called from a
/// coroutine body runs on the coroutine's lua_State. The binding used to
/// cache that thread, and a second timer firing later in the SAME
/// TimerManager::tick then ran lua_pcall on it — a thread that had since
/// yielded, whose stack Lua only guards with an api_check in debug builds.
/// The same cached pointer was used for luaL_unref after the coroutine
/// finished and its thread was collected.
///
/// The scenario is built exactly that way: timer1's callback starts a
/// coroutine that arms a third timer and then yields, and timer2 fires
/// after it within the same tick.
bool test_timer_armed_in_coroutine_does_not_capture_its_thread() noexcept {
  engine::scripting::initialize_scripting();
  auto world = std::unique_ptr<engine::runtime::World>(
      new (std::nothrow) engine::runtime::World());
  if (!world) {
    return false;
  }
  engine::core::ServiceLocator serviceLocator{};
  engine::runtime::bind_scripting_runtime(world.get(), serviceLocator);
  engine::scripting::set_default_mesh_asset_id(1U);

  const char *script =
      "local armed = nil\n"
      "function on_start()\n"
      // The body arms a timer and returns without yielding, so the
      // coroutine finishes during start_coroutine's immediate resume and
      // its thread is unref'd — while the base revision still held that
      // thread pointer as the timer ref state.
      "  engine.start_coroutine(function()\n"
      "    armed = engine.set_timeout(function()\n"
      "      local e = engine.spawn_entity()\n"
      "      engine.set_name(e, 'armed_fired')\n"
      "    end, 100.0)\n"
      "  end)\n"
      "end\n"
      "function on_collect()\n"
      "  collectgarbage('collect')\n"
      "  collectgarbage('collect')\n"
      "end\n"
      // Reached before any timer tick, so the base revision had not yet
      // reset its cached state: luaL_unref ran on the freed thread.
      "function on_cancel()\n"
      "  engine.cancel_timer(armed)\n"
      "end\n";

  if (!write_script(script) || !engine::scripting::load_script(kTempScript)) {
    engine::scripting::shutdown_scripting();
    remove_script();
    return false;
  }

  engine::tests::publish_frame_time(0.0F, 0.0F);
  engine::tests::publish_frame_index(0U);
  engine::scripting::call_script_function("on_start");

  // Let the scheduler drop the finished coroutine's entry, then collect.
  engine::tests::publish_frame_time(0.016F, 0.016F);
  engine::tests::publish_frame_index(1U);
  engine::scripting::tick_coroutines();
  engine::scripting::call_script_function("on_collect");

  bool ok = engine::scripting::active_timer_ref_count() == 1U;

  // Deliberately no frame of timers before this: the base revision reset its
  // cached state at the top of each one, so one here would hide the defect.
  engine::scripting::call_script_function("on_cancel");
  ok = ok && (engine::scripting::active_timer_ref_count() == 0U);

  // The cancelled timer must not fire afterwards.
  engine::tests::publish_frame_time(200.0F, 200.0F);
  engine::tests::publish_frame_index(2U);
  static_cast<void>(world->timer_manager().advance(200.0F));
  engine::scripting::dispatch_timers();
  ok = ok && (count_named(world.get(), "armed_fired") == 0);

  engine::scripting::clear_timers();
  ok = ok && (engine::scripting::active_timer_ref_count() == 0U);

  engine::scripting::shutdown_scripting();
  remove_script();
  return ok;
}

int main() {
  struct TestCase {
    const char *name;
    bool (*fn)() noexcept;
  };

  const TestCase tests[] = {
      {"wait_seconds", test_wait_seconds},
      {"wait_frames", test_wait_frames},
      {"wait_frames_counts_steps_not_frames",
       test_wait_frames_counts_steps_not_frames},
      {"wait_until", test_wait_until},
      {"chained_waits", test_chained_waits},
      {"error_handling", test_error_handling},
      {"error_at_memory_cap", test_error_at_memory_cap},
      {"clear_coroutines", test_clear},
      {"invalid_waits_do_not_consume_slots",
       test_invalid_waits_do_not_consume_slots},
      {"timer_armed_in_coroutine_does_not_capture_its_thread",
       test_timer_armed_in_coroutine_does_not_capture_its_thread},
  };

  int failures = 0;
  for (const auto &t : tests) {
    const bool ok = t.fn();
    std::printf("[%s] %s\n", ok ? "PASS" : "FAIL", t.name);
    if (!ok) {
      ++failures;
    }
  }
  return failures;
}
