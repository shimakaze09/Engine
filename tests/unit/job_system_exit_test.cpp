// Verifies the process ends when it calls exit() while job workers are
// alive (regression #1386). exit() runs static destructors before
// shutdown_job_system can run -- Xlib calls it when the display
// connection is lost -- and the job system must not block there on
// workers that wait for work. A regression hangs, and the test's CTest
// timeout fails it.

#include "engine/core/job_system.h"

#include <cstdio>
#include <cstdlib>

int main() {
  constexpr std::uint32_t kWorkers = 2U;
  if (!engine::core::initialize_job_system(kWorkers)) {
    std::fprintf(stderr, "FAIL: the job system did not start\n");
    return 1;
  }
  if (engine::core::thread_count() != kWorkers + 1U) {
    std::fprintf(stderr, "FAIL: %u threads run jobs, not %u\n",
                 engine::core::thread_count(), kWorkers + 1U);
    return 2;
  }
  std::printf("job_system_exit: exiting with %u workers alive\n", kWorkers);
  std::fflush(stdout);
  std::exit(0);
}
