// Verifies the memory tracker: per-tag counts, snapshots, the reported
// flag that separates an unmeasured tag from an empty one, and MemReport.
// The counts live as long as the process, so the two cases about a tracker
// nothing has reported to run first, and the others measure differences.

#include <cstdio>

#include "engine/core/mem_tracker.h"

#include "../memory_in_use.h"

using namespace engine::core;
using engine::tests::memory_in_use;

static bool test_starts_at_zero() noexcept {
  for (std::size_t i = 0U; i < kMemTagCount; ++i) {
    if (memory_in_use(static_cast<MemTag>(i)) != 0) {
      return false;
    }
  }
  return true;
}

static bool test_alloc_and_free() noexcept {
  const std::int64_t before = memory_in_use(MemTag::Physics);
  mem_tracker_alloc(MemTag::Physics, 1024U);
  if (memory_in_use(MemTag::Physics) - before != 1024) {
    return false;
  }
  mem_tracker_free(MemTag::Physics, 512U);
  if (memory_in_use(MemTag::Physics) - before != 512) {
    return false;
  }
  mem_tracker_free(MemTag::Physics, 512U);
  if (memory_in_use(MemTag::Physics) != before) {
    return false;
  }
  return true;
}

static bool test_multiple_tags() noexcept {
  const std::int64_t renderer = memory_in_use(MemTag::Renderer);
  const std::int64_t audio = memory_in_use(MemTag::Audio);
  const std::int64_t ecs = memory_in_use(MemTag::ECS);
  const std::int64_t physics = memory_in_use(MemTag::Physics);
  mem_tracker_alloc(MemTag::Renderer, 2048U);
  mem_tracker_alloc(MemTag::Audio, 4096U);
  mem_tracker_alloc(MemTag::ECS, 8192U);

  if (memory_in_use(MemTag::Renderer) - renderer != 2048) {
    return false;
  }
  if (memory_in_use(MemTag::Audio) - audio != 4096) {
    return false;
  }
  if (memory_in_use(MemTag::ECS) - ecs != 8192) {
    return false;
  }
  if (memory_in_use(MemTag::Physics) != physics) {
    return false;
  }
  return true;
}

static bool test_snapshot() noexcept {
  MemTagSnapshot before[kMemTagCount]{};
  mem_tracker_snapshot(before, kMemTagCount);
  mem_tracker_alloc(MemTag::Scripting, 100U);
  mem_tracker_alloc(MemTag::Scripting, 200U);
  mem_tracker_free(MemTag::Scripting, 50U);

  MemTagSnapshot snaps[kMemTagCount]{};
  const std::size_t count = mem_tracker_snapshot(snaps, kMemTagCount);
  if (count != kMemTagCount) {
    return false;
  }

  constexpr std::size_t kScripting =
      static_cast<std::size_t>(MemTag::Scripting);
  const MemTagSnapshot &was = before[kScripting];
  const MemTagSnapshot &scripting = snaps[kScripting];
  if (scripting.currentBytes - was.currentBytes != 250) {
    return false;
  }
  if (scripting.totalAllocated - was.totalAllocated != 300U) {
    return false;
  }
  if (scripting.totalFreed - was.totalFreed != 50U) {
    return false;
  }
  return true;
}

static bool test_tag_names() noexcept {
  if (mem_tag_name(MemTag::Physics) == nullptr) {
    return false;
  }
  if (mem_tag_name(MemTag::Renderer) == nullptr) {
    return false;
  }
  if (mem_tag_name(MemTag::Audio) == nullptr) {
    return false;
  }
  if (mem_tag_name(MemTag::Scripting) == nullptr) {
    return false;
  }
  if (mem_tag_name(MemTag::ECS) == nullptr) {
    return false;
  }
  if (mem_tag_name(MemTag::Assets) == nullptr) {
    return false;
  }
  if (mem_tag_name(MemTag::General) == nullptr) {
    return false;
  }
  return true;
}

/// A tag past the last one is refused: no tag's counts move.
static bool test_invalid_tag() noexcept {
  MemTagSnapshot before[kMemTagCount]{};
  mem_tracker_snapshot(before, kMemTagCount);
  mem_tracker_alloc(static_cast<MemTag>(255U), 100U);
  mem_tracker_free(static_cast<MemTag>(255U), 40U);
  mem_tracker_alloc(MemTag::Count, 100U);
  mem_tracker_free(MemTag::Count, 40U);
  MemTagSnapshot after[kMemTagCount]{};
  mem_tracker_snapshot(after, kMemTagCount);
  for (std::size_t i = 0U; i < kMemTagCount; ++i) {
    if ((after[i].currentBytes != before[i].currentBytes) ||
        (after[i].totalAllocated != before[i].totalAllocated) ||
        (after[i].totalFreed != before[i].totalFreed)) {
      return false;
    }
  }
  return true;
}

static bool test_null_snapshot() noexcept {
  if (mem_tracker_snapshot(nullptr, 10U) != 0U) {
    return false;
  }
  return true;
}

/// A tag nothing has reported to reads as unmeasured, not as zero; one
/// that has reported stays measured after everything is freed (#659).
static bool test_reported_flag() noexcept {
  MemTagSnapshot snaps[kMemTagCount]{};
  mem_tracker_snapshot(snaps, kMemTagCount);
  for (const MemTagSnapshot &snap : snaps) {
    if (snap.reported) {
      return false;
    }
  }
  mem_tracker_alloc(MemTag::Audio, 64U);
  mem_tracker_free(MemTag::Audio, 64U);
  mem_tracker_snapshot(snaps, kMemTagCount);
  return snaps[static_cast<std::size_t>(MemTag::Audio)].reported &&
         (snaps[static_cast<std::size_t>(MemTag::Audio)].currentBytes == 0) &&
         !snaps[static_cast<std::size_t>(MemTag::Physics)].reported;
}

/// A report holds its bytes for its lifetime, a second report replaces the
/// first, and release happens exactly once.
static bool test_mem_report() noexcept {
  const std::int64_t ecs = memory_in_use(MemTag::ECS);
  const std::int64_t assets = memory_in_use(MemTag::Assets);
  {
    MemReport report{};
    report.report(MemTag::ECS, 1000U);
    if (memory_in_use(MemTag::ECS) - ecs != 1000) {
      return false;
    }
    report.report(MemTag::Assets, 300U);
    if ((memory_in_use(MemTag::ECS) != ecs) ||
        (memory_in_use(MemTag::Assets) - assets != 300)) {
      return false;
    }
    report.release();
    report.release();
    if (memory_in_use(MemTag::Assets) != assets) {
      return false;
    }
    report.report(MemTag::Assets, 50U);
    if (memory_in_use(MemTag::Assets) - assets != 50) {
      return false;
    }
  }
  return memory_in_use(MemTag::Assets) == assets;
}

/// Runs this executable or test program.
int main() {
  int failures = 0;
  const auto run = [&](const char *name, bool (*fn)()) {
    if (!fn()) {
      std::printf("FAIL: %s\n", name);
      ++failures;
    }
  };

  run("test_starts_at_zero", test_starts_at_zero);
  run("test_reported_flag", test_reported_flag);
  run("test_alloc_and_free", test_alloc_and_free);
  run("test_multiple_tags", test_multiple_tags);
  run("test_snapshot", test_snapshot);
  run("test_tag_names", test_tag_names);
  run("test_invalid_tag", test_invalid_tag);
  run("test_mem_report", test_mem_report);
  run("test_null_snapshot", test_null_snapshot);

  if (failures > 0) {
    std::printf("%d test(s) failed\n", failures);
    return 1;
  }
  std::printf("All mem_tracker tests passed\n");
  return 0;
}
