// Benchmarks ECS sparse-set iteration: warm-up passes plus a median over
// repeated samples so one-off scheduler jitter cannot skew the gated figure,
// the pass's time in units of the reference work (bench_harness.h).

#include "bench_harness.h"

#include <cstdint>
#include <cstdio>
#include <memory>
#include <new>
#include <vector>

#include "engine/core/sparse_set.h"
#include "engine/math/vec3.h"

namespace {

namespace bench = engine::bench;

struct BenchEntity final {
  std::uint32_t index = 0U;
};

struct BenchTransform final {
  engine::math::Vec3 position = engine::math::Vec3(0.0F, 0.0F, 0.0F);
};

struct BenchRigidBody final {
  engine::math::Vec3 velocity = engine::math::Vec3(0.0F, 0.0F, 0.0F);
};

constexpr std::size_t kEntityCount = 50000U;
constexpr std::size_t kWarmupPasses = 3U;
constexpr std::size_t kSamplePasses = 15U;

using TransformSet = engine::core::SparseSet<BenchEntity, BenchTransform,
                                             kEntityCount, kEntityCount>;
using RigidBodySet = engine::core::SparseSet<BenchEntity, BenchRigidBody,
                                             kEntityCount, kEntityCount>;

/// Times a single iteration pass over both component sets.
bool measure_pass(const TransformSet &transforms,
                  const RigidBodySet &rigidBodies, double *outIterMs,
                  std::size_t *outVisited) noexcept {
  if ((outIterMs == nullptr) || (outVisited == nullptr)) {
    return false;
  }

  const bench::Clock::time_point start = bench::Clock::now();
  std::size_t visited = 0U;
  float checksum = 0.0F;

  for (std::size_t i = 0U; i < transforms.count(); ++i) {
    const BenchEntity entity = transforms.entity_at(i);
    const BenchRigidBody *body = rigidBodies.get_ptr(entity);
    if (body == nullptr) {
      continue;
    }

    const BenchTransform &transform = transforms.component_at(i);
    checksum += transform.position.x + transform.position.z + body->velocity.x;
    ++visited;
  }

  *outIterMs = bench::ms_since(start);
  if (checksum <= 0.0F) {
    return false;
  }

  *outVisited = visited;
  return visited == kEntityCount;
}

/// Populates the sets, warms up, then reports the median sampled pass time.
bool run_benchmark(double *outIterMs, std::size_t *outVisited) noexcept {
  if ((outIterMs == nullptr) || (outVisited == nullptr)) {
    return false;
  }

  auto transforms =
      std::unique_ptr<TransformSet>(new (std::nothrow) TransformSet());
  auto rigidBodies =
      std::unique_ptr<RigidBodySet>(new (std::nothrow) RigidBodySet());
  if (!transforms || !rigidBodies) {
    return false;
  }

  for (std::size_t i = 1U; i <= kEntityCount; ++i) {
    const BenchEntity entity{static_cast<std::uint32_t>(i)};

    BenchTransform transform{};
    transform.position =
        engine::math::Vec3(static_cast<float>(i), 1.0F, static_cast<float>(i));

    BenchRigidBody body{};
    body.velocity = engine::math::Vec3(1.0F, 0.0F, 1.0F);

    if (!transforms->add(entity, transform) ||
        !rigidBodies->add(entity, body)) {
      return false;
    }
  }

  std::vector<double> samples;
  std::size_t visited = 0U;
  for (std::size_t pass = 0U; pass < (kWarmupPasses + kSamplePasses); ++pass) {
    double passMs = 0.0;
    if (!measure_pass(*transforms, *rigidBodies, &passMs, &visited)) {
      return false;
    }
    if (pass >= kWarmupPasses) {
      samples.push_back(passMs);
    }
  }

  *outIterMs = bench::median(samples);
  *outVisited = visited;
  return true;
}

} // namespace

/// Runs the benchmark; --json-out writes its figures.
int main(int argc, char **argv) {
  bench::ReferenceWork reference;
  const double before = reference.time_ms();
  double iterMs = 0.0;
  std::size_t visited = 0U;
  if (!run_benchmark(&iterMs, &visited)) {
    std::fprintf(stderr, "FAIL: ecs benchmark execution\n");
    return 1;
  }
  const double referenceMs = 0.5 * (before + reference.time_ms());
  bench::Report report;
  report.add("ecs_entities", static_cast<double>(visited));
  report.add("ecs_iterate_ms", iterMs);
  report.add("ecs_iterate_cost", iterMs / referenceMs);
  return report.finish(argc, argv);
}
