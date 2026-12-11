// Verifies core::local_time (engine/core/local_time.h): converting a time
// to the local calendar and back with std::mktime returns the same
// instant for times across a year, so the conversion is the local one,
// whatever the machine's time zone; and local_time_now lies between two
// readings of the clock taken around it.

#include "../test_harness.h"
#include "engine/core/local_time.h"

#include <ctime>

namespace {

engine::tests::TestContext g_tests;

void check_round_trip() noexcept {
  // Noon on 1 January 2026 UTC, then every 23 hours for a year, so the
  // samples cover every month, both sides of any daylight-saving change
  // and every hour of the day.
  constexpr std::time_t kStart = 1767268800;
  constexpr std::time_t kStep = 23 * 60 * 60;
  bool all = true;
  for (int i = 0; i < 400; ++i) {
    const std::time_t when = kStart + (kStep * i);
    std::tm local = engine::core::local_time(when);
    all = all && (std::mktime(&local) == when);
  }
  g_tests.check(all, "local time converts back to the same instant");
}

void check_now() noexcept {
  const std::time_t before = std::time(nullptr);
  std::tm now = engine::core::local_time_now();
  const std::time_t after = std::time(nullptr);
  const std::time_t read = std::mktime(&now);
  g_tests.check((read >= before) && (read <= after),
                "local_time_now is the time now");
}

} // namespace

int main() {
  check_round_trip();
  check_now();
  return g_tests.finish("local_time");
}
