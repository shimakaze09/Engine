// Benchmarks the two cvar read paths against a registry filled to the
// size a running engine carries: the by-name path (mutex plus a string
// scan of the table) and the handle path (lock-free atomic loads). The
// gate metric is their ratio, handle cost over name cost, which is
// machine-independent enough to hold on any CI runner and pins the hot-path
// property the renderer flush, streaming pump, and frame pipeline rely on:
// a handle read must stay a small fraction of a name read. The absolute
// nanoseconds are reported as diagnostics.

#include "bench_harness.h"

#include <cstdint>
#include <cstdio>
#include <vector>

#include "engine/core/cvar.h"

namespace {

namespace bench = engine::bench;

// A registry as full as a running engine's (renderer, physics, audio,
// streaming, editor knobs), so the name scan pays its real cost; the
// benchmarked cvars sit at the end where a scan is longest.
constexpr std::size_t kFillerCount = 200U;
constexpr std::size_t kReadsPerSample = 20000U;
constexpr std::size_t kWarmupPasses = 3U;
constexpr std::size_t kSamplePasses = 15U;

char g_fillerNames[kFillerCount][24] = {};

/// Fills the registry and registers the three benchmarked cvars last.
bool populate_registry() noexcept {
  if (!engine::core::initialize_cvars()) {
    return false;
  }
  for (std::size_t i = 0U; i < kFillerCount; ++i) {
    std::snprintf(g_fillerNames[i], sizeof(g_fillerNames[i]),
                  "bench.filler_%03zu", i);
    if (!engine::core::cvar_register_int(g_fillerNames[i],
                                         static_cast<int>(i), "filler")) {
      return false;
    }
  }
  return engine::core::cvar_register_bool("bench.flag", true, "bench") &&
         engine::core::cvar_register_int("bench.count", 3, "bench") &&
         engine::core::cvar_register_float("bench.scale", 0.5F, "bench");
}

/// The nanoseconds one of a sample's reads took, all begun at `start`.
double ns_per_read(bench::Clock::time_point start) noexcept {
  return bench::ms_since(start) * 1.0e6 /
         static_cast<double>(kReadsPerSample * 3U);
}

/// One sample of the by-name path: the three reads the flush shape does
/// (bool, int, float), kReadsPerSample times. The checksum keeps the reads
/// observable so the compiler cannot drop them.
double measure_name_reads_ns(double *checksum) noexcept {
  const bench::Clock::time_point start = bench::Clock::now();
  double sum = 0.0;
  for (std::size_t i = 0U; i < kReadsPerSample; ++i) {
    sum += engine::core::cvar_get_bool("bench.flag", false) ? 1.0 : 0.0;
    sum += engine::core::cvar_get_int("bench.count", 0);
    sum += engine::core::cvar_get_float("bench.scale", 0.0F);
  }
  const double ns = ns_per_read(start);
  *checksum += sum;
  return ns;
}

/// One sample of the handle path over the same three reads.
double measure_handle_reads_ns(double *checksum) noexcept {
  engine::core::CVarRef flag{"bench.flag"};
  engine::core::CVarRef count{"bench.count"};
  engine::core::CVarRef scale{"bench.scale"};
  const bench::Clock::time_point start = bench::Clock::now();
  double sum = 0.0;
  for (std::size_t i = 0U; i < kReadsPerSample; ++i) {
    sum += flag.get_bool(false) ? 1.0 : 0.0;
    sum += count.get_int(0);
    sum += scale.get_float(0.0F);
  }
  const double ns = ns_per_read(start);
  *checksum += sum;
  return ns;
}

/// Warms up, then reports the median per-read cost of both paths.
bool run_benchmark(double *outNameNs, double *outHandleNs) noexcept {
  if (!populate_registry()) {
    return false;
  }

  std::vector<double> nameSamples;
  std::vector<double> handleSamples;
  double checksum = 0.0;
  for (std::size_t pass = 0U; pass < (kWarmupPasses + kSamplePasses); ++pass) {
    const double nameNs = measure_name_reads_ns(&checksum);
    const double handleNs = measure_handle_reads_ns(&checksum);
    if (pass >= kWarmupPasses) {
      nameSamples.push_back(nameNs);
      handleSamples.push_back(handleNs);
    }
  }
  engine::core::shutdown_cvars();

  // Each read contributes 1 + 3 + 0.5 per iteration on both paths.
  const double expected = 4.5 * static_cast<double>(kReadsPerSample) *
                          static_cast<double>(2U * (kWarmupPasses + kSamplePasses));
  if (checksum != expected) {
    std::printf("FAIL: cvar reads returned unexpected values\n");
    return false;
  }

  *outNameNs = bench::median(nameSamples);
  *outHandleNs = bench::median(handleSamples);
  return (*outNameNs > 0.0) && (*outHandleNs > 0.0);
}

} // namespace

/// Runs the benchmark; --json-out writes its figures.
int main(int argc, char **argv) {
  double nameNs = 0.0;
  double handleNs = 0.0;
  if (!run_benchmark(&nameNs, &handleNs)) {
    std::fprintf(stderr, "FAIL: cvar lookup benchmark execution\n");
    return 1;
  }
  bench::Report report;
  report.add("cvar_name_read_ns", nameNs);
  report.add("cvar_handle_read_ns", handleNs);
  report.add("cvar_handle_read_ratio", handleNs / nameNs);
  return report.finish(argc, argv);
}
