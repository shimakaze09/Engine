// Benchmarks the fixed-step physics pipeline: one discarded warm-up
// simulation plus a median over repeated full-simulation samples so a
// single jittery run cannot skew the gated figures, a step's time in units
// of the reference work (bench_harness.h).

#include "bench_harness.h"

#include <cstdio>
#include <memory>
#include <new>
#include <vector>

#include "../physics_step.h"

#include "engine/math/vec3.h"
#include "engine/runtime/physics_bridge.h"
#include "engine/runtime/world.h"

namespace {

namespace bench = engine::bench;

constexpr std::size_t kBodyCount = 1000U;
constexpr int kSimulationSteps = 120;
constexpr std::size_t kWarmupRuns = 1U;
constexpr std::size_t kSampleRuns = 5U;

// Dense cluster: 96 overlapping boxes saturate the collision-pair cap so
// pair bookkeeping and the manifold cache dominate the step cost.
constexpr std::size_t kDenseBodyCount = 96U;
constexpr int kDenseSimulationSteps = 60;

bool setup_world(engine::runtime::World *world) noexcept {
  if (world == nullptr) {
    return false;
  }

  world->end_frame_phase();

  for (std::size_t i = 0U; i < kBodyCount; ++i) {
    const engine::runtime::Entity entity = world->create_entity();
    if (entity == engine::runtime::kInvalidEntity) {
      return false;
    }

    engine::runtime::Transform transform{};
    transform.position = engine::math::Vec3(
        static_cast<float>(i % 50U), 10.0F + static_cast<float>(i / 50U), 0.0F);

    engine::runtime::RigidBody body{};
    body.inverseMass = 1.0F;

    engine::runtime::Collider collider{};
    collider.halfExtents = engine::math::Vec3(0.25F, 0.25F, 0.25F);

    if (!world->add_transform(entity, transform) ||
        !world->add_rigid_body(entity, body) ||
        !world->add_collider(entity, collider)) {
      return false;
    }
  }

  return true;
}

/// Populates the dense pair-cap cluster mirroring the bookkeeping unit test.
bool setup_dense_world(engine::runtime::World *world) noexcept {
  if (world == nullptr) {
    return false;
  }

  world->end_frame_phase();

  for (std::size_t i = 0U; i < kDenseBodyCount; ++i) {
    const engine::runtime::Entity entity = world->create_entity();
    if (entity == engine::runtime::kInvalidEntity) {
      return false;
    }

    engine::runtime::Transform transform{};
    transform.position = engine::math::Vec3(
        static_cast<float>(i % 6U) * 0.1F, static_cast<float>(i / 6U) * 0.1F,
        0.0F);

    engine::runtime::RigidBody body{};
    body.inverseMass = 1.0F;

    engine::runtime::Collider collider{};
    collider.halfExtents = engine::math::Vec3(0.5F, 0.5F, 0.5F);

    if (!world->add_transform(entity, transform) ||
        !world->add_rigid_body(entity, body) ||
        !world->add_collider(entity, collider)) {
      return false;
    }
  }

  return true;
}

/// Times one full fresh-world simulation and reports its mean per-step ms.
bool measure_run(bool (*setup)(engine::runtime::World *), int steps,
                 double *outStepMs) noexcept {
  if ((setup == nullptr) || (outStepMs == nullptr)) {
    return false;
  }

  auto world = std::unique_ptr<engine::runtime::World>(
      new (std::nothrow) engine::runtime::World());
  if (!world) {
    return false;
  }

  if (!setup(world.get())) {
    return false;
  }

  const bench::Clock::time_point start = bench::Clock::now();

  for (int step = 0; step < steps; ++step) {
    world->begin_update_phase();
    if (!engine::tests::step_physics(*world, 1.0F / 60.0F)) {
      return false;
    }
    if (!engine::runtime::resolve_collisions(*world)) {
      return false;
    }
    world->commit_update_phase();
    world->begin_render_prep_phase();
    world->end_frame_phase();
  }

  *outStepMs = bench::ms_since(start) / static_cast<double>(steps);
  return true;
}

/// Discards warm-up runs, then reports the median sampled per-step time.
bool run_benchmark(bool (*setup)(engine::runtime::World *), int steps,
                   double *outStepMs) noexcept {
  if (outStepMs == nullptr) {
    return false;
  }

  std::vector<double> samples;
  for (std::size_t run = 0U; run < (kWarmupRuns + kSampleRuns); ++run) {
    double runStepMs = 0.0;
    if (!measure_run(setup, steps, &runStepMs)) {
      return false;
    }
    if (run >= kWarmupRuns) {
      samples.push_back(runStepMs);
    }
  }

  *outStepMs = bench::median(samples);
  return true;
}

} // namespace

/// Runs the benchmark; --json-out writes its figures.
int main(int argc, char **argv) {
  bench::ReferenceWork reference;
  const double before = reference.time_ms();
  double stepMs = 0.0;
  if (!run_benchmark(&setup_world, kSimulationSteps, &stepMs)) {
    std::fprintf(stderr, "FAIL: physics benchmark execution\n");
    return 1;
  }

  double denseStepMs = 0.0;
  if (!run_benchmark(&setup_dense_world, kDenseSimulationSteps,
                     &denseStepMs)) {
    std::fprintf(stderr, "FAIL: physics dense benchmark execution\n");
    return 1;
  }
  const double referenceMs = 0.5 * (before + reference.time_ms());
  bench::Report report;
  report.add("physics_step_ms", stepMs);
  report.add("physics_step_cost", stepMs / referenceMs);
  report.add("physics_dense_step_ms", denseStepMs);
  report.add("physics_dense_step_cost", denseStepMs / referenceMs);
  return report.finish(argc, argv);
}
