// Verifies the CPU profiler: a frame's scopes come back in order with their
// depth, parent and time once the frame ends, one too deep is dropped without
// closing its parent, and one opened while no profiler runs is refused without
// a word.

#include <cstdio>
#include <cstring>

#include "engine/core/logging.h"
#include "engine/core/profiler.h"

using namespace engine::core;

namespace {

bool test_init_shutdown() noexcept {
  if (!initialize_profiler()) {
    return false;
  }
  shutdown_profiler();
  return true;
}

bool test_frame_boundaries() noexcept {
  if (!initialize_profiler()) {
    return false;
  }

  profiler_begin_frame();
  profiler_end_frame();

  const float frameMs = profiler_frame_time_ms();
  if (frameMs < 0.0F) {
    shutdown_profiler();
    return false;
  }

  shutdown_profiler();
  return true;
}

bool test_scope_push_pop() noexcept {
  if (!initialize_profiler()) {
    return false;
  }

  profiler_begin_frame();
  {
    ProfileScope scope("test_scope");
    volatile int dummy = 0;
    for (int i = 0; i < 100; ++i) {
      dummy = dummy + i;
    }
  }
  profiler_end_frame();

  ProfileEntry entries[16] = {};
  const std::size_t count = profiler_get_entries(entries, 16);
  if (count != 1U) {
    shutdown_profiler();
    return false;
  }
  if (std::strcmp(entries[0].name, "test_scope") != 0) {
    shutdown_profiler();
    return false;
  }
  if (entries[0].depth != 0U) {
    shutdown_profiler();
    return false;
  }
  if (entries[0].durationMs < 0.0F) {
    shutdown_profiler();
    return false;
  }
  if (entries[0].parentIndex != 0xFFFFFFFFU) {
    shutdown_profiler();
    return false;
  }

  shutdown_profiler();
  return true;
}

bool test_nested_scopes() noexcept {
  if (!initialize_profiler()) {
    return false;
  }

  profiler_begin_frame();
  profiler_begin_scope("outer");
  profiler_begin_scope("inner");
  profiler_end_scope();
  profiler_end_scope();
  profiler_end_frame();

  ProfileEntry entries[16] = {};
  const std::size_t count = profiler_get_entries(entries, 16);
  if (count != 2U) {
    shutdown_profiler();
    return false;
  }
  if (entries[0].depth != 0U) {
    shutdown_profiler();
    return false;
  }
  if (entries[1].depth != 1U) {
    shutdown_profiler();
    return false;
  }
  if (std::strcmp(entries[0].name, "outer") != 0) {
    shutdown_profiler();
    return false;
  }
  if (std::strcmp(entries[1].name, "inner") != 0) {
    shutdown_profiler();
    return false;
  }
  if (entries[0].parentIndex != 0xFFFFFFFFU) {
    shutdown_profiler();
    return false;
  }
  if (entries[1].parentIndex != 0U) {
    shutdown_profiler();
    return false;
  }

  shutdown_profiler();
  return true;
}

bool test_profile_scope_macro_alias() noexcept {
  if (!initialize_profiler()) {
    return false;
  }

  profiler_begin_frame();
  {
    PROFILE_SCOPE("macro_scope");
    volatile int sink = 0;
    for (int i = 0; i < 64; ++i) {
      sink = sink + i;
    }
  }
  profiler_end_frame();

  ProfileEntry entries[8] = {};
  const std::size_t count = profiler_get_entries(entries, 8);
  if (count != 1U) {
    shutdown_profiler();
    return false;
  }
  if (std::strcmp(entries[0].name, "macro_scope") != 0) {
    shutdown_profiler();
    return false;
  }

  shutdown_profiler();
  return true;
}

bool test_flame_layout_helper() noexcept {
  ProfileEntry entries[4] = {};
  entries[0].name = "root_a";
  entries[0].durationMs = 2.0F;
  entries[0].depth = 0U;
  entries[0].parentIndex = 0xFFFFFFFFU;

  entries[1].name = "child_a1";
  entries[1].durationMs = 1.0F;
  entries[1].depth = 1U;
  entries[1].parentIndex = 0U;

  entries[2].name = "child_a2";
  entries[2].durationMs = 0.5F;
  entries[2].depth = 1U;
  entries[2].parentIndex = 0U;

  entries[3].name = "root_b";
  entries[3].durationMs = 3.0F;
  entries[3].depth = 0U;
  entries[3].parentIndex = 99U; // invalid parent should be treated as root.

  float starts[4] = {};
  std::uint32_t maxDepth = 0U;
  if (!profiler_compute_flame_starts(entries, 4U, starts, &maxDepth)) {
    return false;
  }

  if (maxDepth != 1U) {
    return false;
  }
  if ((starts[0] != 0.0F) || (starts[1] != 0.0F) || (starts[2] != 1.0F) ||
      (starts[3] != 2.0F)) {
    return false;
  }

  return true;
}

bool test_double_buffer() noexcept {
  if (!initialize_profiler()) {
    return false;
  }

  // Frame 1.
  profiler_begin_frame();
  profiler_begin_scope("frame1_scope");
  profiler_end_scope();
  profiler_end_frame();

  // Frame 2 — write buffer is overwritten.
  profiler_begin_frame();
  profiler_begin_scope("frame2_scope_a");
  profiler_end_scope();
  profiler_begin_scope("frame2_scope_b");
  profiler_end_scope();
  profiler_end_frame();

  // Read buffer should have frame 2 entries.
  ProfileEntry entries[16] = {};
  const std::size_t count = profiler_get_entries(entries, 16);
  if (count != 2U) {
    shutdown_profiler();
    return false;
  }
  if (std::strcmp(entries[0].name, "frame2_scope_a") != 0) {
    shutdown_profiler();
    return false;
  }
  if (std::strcmp(entries[1].name, "frame2_scope_b") != 0) {
    shutdown_profiler();
    return false;
  }

  shutdown_profiler();
  return true;
}

bool test_dropped_scope_does_not_pop_parent() noexcept {
  if (!initialize_profiler()) {
    return false;
  }

  profiler_begin_frame();
  constexpr std::size_t kProfilerMaxDepth = 16U;
  for (std::size_t i = 0U; i < kProfilerMaxDepth; ++i) {
    if (!profiler_begin_scope("depth")) {
      shutdown_profiler();
      return false;
    }
  }

  {
    ProfileScope dropped("overflow");
  }

  const bool pushedAfterDroppedScope = profiler_begin_scope("after_overflow");
  if (pushedAfterDroppedScope) {
    profiler_end_scope();
  }
  for (std::size_t i = 0U; i < kProfilerMaxDepth; ++i) {
    profiler_end_scope();
  }
  profiler_end_frame();

  shutdown_profiler();
  return !pushedAfterDroppedScope;
}

bool test_null_out() noexcept {
  if (!initialize_profiler()) {
    return false;
  }

  profiler_begin_frame();
  profiler_end_frame();

  std::size_t count = profiler_get_entries(nullptr, 10);
  if (count != 0U) {
    shutdown_profiler();
    return false;
  }

  ProfileEntry e{};
  count = profiler_get_entries(&e, 0);
  if (count != 0U) {
    shutdown_profiler();
    return false;
  }

  shutdown_profiler();
  return true;
}

int g_linesLogged = 0;
void count_lines(LogLevel, const char *, const char *, void *) noexcept {
  ++g_linesLogged;
}

/// A program may run profiled code, as presenting a frame is, without having
/// started the profiler; a warning would blame the thread.
bool test_scope_without_profiler() noexcept {
  if (!initialize_logging() || !log_register_sink(&count_lines, nullptr)) {
    return false;
  }
  const bool refused = !profiler_begin_scope("nobody listens");
  const int lines = g_linesLogged;
  log_unregister_sink(&count_lines, nullptr);
  shutdown_logging();
  return refused && (lines == 0);
}

} // namespace

/// Runs this executable or test program.
int main() {
  int passed = 0;
  int failed = 0;

  auto run = [&](const char *name, bool (*fn)() noexcept) {
    if (fn()) {
      ++passed;
      std::printf("  PASS  %s\n", name);
    } else {
      ++failed;
      std::printf("  FAIL  %s\n", name);
    }
  };

  std::printf("--- profiler tests ---\n");
  run("init_shutdown", &test_init_shutdown);
  run("frame_boundaries", &test_frame_boundaries);
  run("scope_push_pop", &test_scope_push_pop);
  run("nested_scopes", &test_nested_scopes);
  run("profile_scope_macro_alias", &test_profile_scope_macro_alias);
  run("flame_layout_helper", &test_flame_layout_helper);
  run("double_buffer", &test_double_buffer);
  run("dropped_scope_does_not_pop_parent",
      &test_dropped_scope_does_not_pop_parent);
  run("null_out", &test_null_out);
  run("scope_without_profiler", &test_scope_without_profiler);

  std::printf("--- %d passed, %d failed ---\n", passed, failed);
  return (failed > 0) ? 1 : 0;
}
