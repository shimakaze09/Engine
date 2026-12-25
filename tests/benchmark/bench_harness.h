// What the benchmark programs share: a steady clock, the median of repeated
// samples, the reference work a cost is measured against, and the figures a
// run hands to tools/ci/run_perf_gate.py. Milliseconds say how fast this
// machine is as much as how fast the engine is, and CI's runners differ by
// half and more. So a gated figure is a ratio: one size over another, or a
// time over the reference work's, which the machine's speed divides out of.

#pragma once

#include <algorithm>
#include <array>
#include <chrono>
#include <cstddef>
#include <cstdint>
#include <cstdio>
#include <cstring>
#include <string>
#include <utility>
#include <vector>

#include "engine/core/atomic_file.h"

namespace engine::bench {

using Clock = std::chrono::steady_clock;

/// The milliseconds since `start`.
inline double ms_since(Clock::time_point start) noexcept {
  return std::chrono::duration<double, std::milli>(Clock::now() - start)
      .count();
}

/// The median of `samples`, which it sorts; 0 for none.
inline double median(std::vector<double> &samples) noexcept {
  if (samples.empty()) {
    return 0.0;
  }
  std::sort(samples.begin(), samples.end());
  const std::size_t mid = samples.size() / 2U;
  return ((samples.size() % 2U) != 0U)
             ? samples[mid]
             : 0.5 * (samples[mid - 1U] + samples[mid]);
}

/// The reference work: what the engine's loops are made of, on data of fixed
/// size. Arithmetic over an array of moving points, a walk through a table
/// larger than the first cache, each step of which names the next, and a
/// sort of keys. The same on every run.
class ReferenceWork final {
public:
  ReferenceWork() : m_points(kPoints), m_next(kTable), m_keys(kKeys) {
    // One cycle through the whole table, in an order no prefetcher follows: a
    // step of the form 4n + 1 with an odd offset meets every entry once.
    for (std::uint32_t i = 0U; i < kTable; ++i) {
      m_next[i] = ((i * 40501U) + 12345U) % kTable;
    }
  }

  /// Does the work `kRounds` times over; the median round in milliseconds.
  double time_ms() {
    std::vector<double> rounds;
    for (std::size_t round = 0U; round < kRounds; ++round) {
      const Clock::time_point start = Clock::now();
      run();
      rounds.push_back(ms_since(start));
    }
    return median(rounds);
  }

private:
  struct Point final {
    std::array<float, 3> position{};
    std::array<float, 3> velocity{1.0F, 0.5F, 0.25F};
  };

  void run() {
    for (Point &point : m_points) {
      for (std::size_t axis = 0U; axis < 3U; ++axis) {
        point.position[axis] += point.velocity[axis] * 0.0166F;
        point.velocity[axis] *= 0.999F;
      }
      if (point.position[1] > 4.0F) {
        point.velocity[1] = -point.velocity[1];
      }
    }
    std::uint32_t at = m_sum % kTable;
    for (std::size_t step = 0U; step < kSteps; ++step) {
      at = m_next[at];
      m_sum += at;
    }
    std::uint64_t key = 0x9E3779B97F4A7C15ULL;
    for (std::uint64_t &slot : m_keys) {
      key ^= key << 13U;
      key ^= key >> 7U;
      key ^= key << 17U;
      slot = key;
    }
    std::sort(m_keys.begin(), m_keys.end());
    m_sum += static_cast<std::uint32_t>(m_keys[kKeys / 2U]) +
             static_cast<std::uint32_t>(m_points[kPoints / 2U].position[0]);
  }

  static constexpr std::size_t kPoints = 32768U;
  static constexpr std::uint32_t kTable = 65536U;
  static constexpr std::size_t kSteps = 65536U;
  static constexpr std::size_t kKeys = 8192U;
  static constexpr std::size_t kRounds = 9U;

  std::vector<Point> m_points;
  std::vector<std::uint32_t> m_next;
  std::vector<std::uint64_t> m_keys;
  /// Read back by the next round, so that no round can be left out.
  std::uint32_t m_sum = 1U;
};

/// The figures of one run, by the names the gate reads them by.
class Report final {
public:
  /// Adds `value` under `name`, and prints it.
  void add(const std::string &name, double value) {
    std::printf("  %-34s %12.4f\n", name.c_str(), value);
    m_figures.emplace_back(name, value);
  }

  /// Writes the figures as JSON to the path after --json-out, when the
  /// command line has one. The program's exit code: 0, or 3 for a failed
  /// write.
  int finish(int argc, char **argv) const {
    const char *path = nullptr;
    for (int i = 1; (i + 1) < argc; ++i) {
      path = (std::strcmp(argv[i], "--json-out") == 0) ? argv[i + 1] : path;
    }
    if (path == nullptr) {
      return 0;
    }
    std::string text = "{";
    char number[64] = {};
    for (const auto &[name, value] : m_figures) {
      std::snprintf(number, sizeof(number), "%.6f", value);
      text += (text.size() > 1U) ? ",\n  \"" : "\n  \"";
      text += name + "\": " + number;
    }
    text += "\n}\n";
    if (!core::atomic_write_file(path, text.data(), text.size())) {
      std::fprintf(stderr, "FAIL: could not write %s\n", path);
      return 3;
    }
    return 0;
  }

private:
  std::vector<std::pair<std::string, double>> m_figures;
};

} // namespace engine::bench
