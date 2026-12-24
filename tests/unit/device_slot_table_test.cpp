// Verifies the render-device generational slot table (#165): allocated
// handles resolve to their payload, release bumps the slot generation so
// stale handle copies fail resolve instead of aliasing the slot's next
// occupant, exhaustion reports failure instead of recycling live slots,
// free_count tracks the slots allocate can still hand out,
// clear() invalidates every outstanding handle, and the invalid encoding
// (0) never resolves.

#include "device_slot_table.h"

#include <cstdint>
#include <cstdio>

namespace {

using engine::renderer::device_slot_detail::DeviceSlotTable;

int g_failures = 0;

#define CHECK(cond, msg)                                                       \
  do {                                                                         \
    if (!(cond)) {                                                             \
      std::fprintf(stderr, "FAIL: %s (line %d)\n", (msg), __LINE__);           \
      ++g_failures;                                                            \
    }                                                                          \
  } while (false)

struct Payload final {
  std::uint32_t value = 0U;
};

/// How many entries of `table` are live.
template <typename Table> std::size_t live_count(Table &table) noexcept {
  std::size_t count = 0U;
  table.for_each_live([&count](const Payload &) noexcept { ++count; });
  return count;
}

void test_allocate_resolve_release() noexcept {
  DeviceSlotTable<Payload, 8U> table{};

  CHECK(table.resolve(0U) == nullptr, "invalid encoding never resolves");

  const std::uint32_t handle = table.allocate(Payload{42U});
  CHECK(handle != 0U, "allocation returns a nonzero handle");
  Payload *payload = table.resolve(handle);
  CHECK((payload != nullptr) && (payload->value == 42U),
        "live handle resolves to its payload");
  CHECK(live_count(table) == 1U, "one live entry after allocation");

  CHECK(table.release(handle), "release succeeds for a live handle");
  CHECK(table.resolve(handle) == nullptr, "released handle is stale");
  CHECK(!table.release(handle), "double release reports stale");
  CHECK(live_count(table) == 0U, "no live entries after release");
}

void test_stale_handle_does_not_alias_reused_slot() noexcept {
  DeviceSlotTable<Payload, 4U> table{};

  const std::uint32_t first = table.allocate(Payload{1U});
  CHECK(table.release(first), "first occupant released");

  // The freed slot is reused; the old handle must keep failing resolve.
  const std::uint32_t second = table.allocate(Payload{2U});
  CHECK(second != 0U, "slot reuse allocates");
  CHECK(second != first, "reused slot encodes a new generation");
  CHECK(table.resolve(first) == nullptr,
        "stale handle rejects instead of aliasing the reused slot");
  Payload *payload = table.resolve(second);
  CHECK((payload != nullptr) && (payload->value == 2U),
        "new occupant resolves normally");
}

void test_exhaustion_reports_failure() noexcept {
  DeviceSlotTable<Payload, 4U> table{}; // 3 usable slots (slot 0 reserved)

  CHECK(table.free_count() == 3U, "a fresh table counts its usable slots");
  std::uint32_t handles[3] = {};
  for (std::uint32_t i = 0U; i < 3U; ++i) {
    handles[i] = table.allocate(Payload{i});
    CHECK(handles[i] != 0U, "allocation inside capacity succeeds");
    CHECK(table.free_count() == 2U - i, "each allocation takes one slot");
  }
  CHECK(table.allocate(Payload{99U}) == 0U,
        "allocation past capacity fails instead of recycling live slots");
  CHECK(table.free_count() == 0U, "a full table has no free slot");
  for (std::uint32_t i = 0U; i < 3U; ++i) {
    CHECK(table.resolve(handles[i]) != nullptr,
          "live handles survive an exhausted allocation");
  }

  CHECK(table.release(handles[1]), "releasing frees capacity");
  CHECK(table.free_count() == 1U, "a released slot counts as free");
  CHECK(table.allocate(Payload{7U}) != 0U,
        "allocation succeeds again after a release");
}

void test_clear_invalidates_all_handles() noexcept {
  DeviceSlotTable<Payload, 8U> table{};

  const std::uint32_t a = table.allocate(Payload{1U});
  const std::uint32_t b = table.allocate(Payload{2U});
  table.clear();
  CHECK(table.resolve(a) == nullptr, "clear invalidates the first handle");
  CHECK(table.resolve(b) == nullptr, "clear invalidates the second handle");
  CHECK(live_count(table) == 0U, "clear leaves no live entries");

  const std::uint32_t reused = table.allocate(Payload{3U});
  CHECK(reused != 0U, "allocation works after clear");
  CHECK((reused != a) && (reused != b),
        "post-clear handles never repeat pre-clear encodings");
}

void test_generation_wrap_skips_zero() noexcept {
  // 28 slot bits leave a 4-bit generation field (mask 15), so the wrap in
  // next_generation runs on the 15th release instead of the 2^31st. The
  // default instantiation cannot reach it in any test.
  using NarrowTable = DeviceSlotTable<Payload, 2U, 28U>;
  static_assert(NarrowTable::kSlotBits == 28U);
  constexpr std::uint32_t kGenerationMask = 0xFU;
  NarrowTable table{};

  // 40 cycles crosses the wrap twice. Every handle must be nonzero, every
  // generation field must stay inside [1, mask] (zero is the invalid
  // encoding and must never be issued), and each cycle's handle must be
  // stale by the next one — including across the wrap, where a table that
  // reset to zero instead of one would hand out a handle that decodes as
  // invalid, and one that skipped the wrap would overflow into the slot
  // bits. Aliasing after a full 15-cycle period is the documented limit
  // of a 4-bit field, not a defect, so it is not asserted either way.
  std::uint32_t previous = 0U;
  bool sawWrap = false;
  std::uint32_t previousGeneration = 0U;
  for (int cycle = 0; cycle < 40; ++cycle) {
    const std::uint32_t handle = table.allocate(Payload{0U});
    CHECK(handle != 0U, "cycled slot allocates");
    const std::uint32_t generation = handle >> NarrowTable::kSlotBits;
    CHECK((generation >= 1U) && (generation <= kGenerationMask),
          "generation field stays inside [1, mask]");
    if (previous != 0U) {
      CHECK(table.resolve(previous) == nullptr,
            "previous cycle's handle is stale");
      if (generation < previousGeneration) {
        sawWrap = true;
        CHECK(generation == 1U, "wrapped generation restarts at one");
      }
    }
    CHECK(table.release(handle), "cycled slot releases");
    previous = handle;
    previousGeneration = generation;
  }
  CHECK(sawWrap, "40 cycles drove the generation field through its wrap");
}

} // namespace

/// Runs this executable or test program.
int main() {
  std::printf("=== Device Slot Table Unit Tests ===\n");

  test_allocate_resolve_release();
  test_stale_handle_does_not_alias_reused_slot();
  test_exhaustion_reports_failure();
  test_clear_invalidates_all_handles();
  test_generation_wrap_skips_zero();

  std::printf("\n%s (%d failure(s))\n",
              g_failures == 0 ? "ALL PASSED" : "FAILED", g_failures);
  return g_failures == 0 ? 0 : 1;
}
