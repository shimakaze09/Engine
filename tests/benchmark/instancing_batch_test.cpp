// Benchmarks what the renderer does with a frame's draws before it issues
// them: 10,000 of one mesh and material submitted, sorted by key and folded
// into batches, which must come to one. The gated figure is the median time
// in units of the reference work (bench_harness.h).

#include "bench_harness.h"

#include "engine/renderer/command_buffer.h"

#include <cstdint>
#include <cstdio>
#include <memory>
#include <vector>

namespace {

namespace bench = engine::bench;
namespace renderer = engine::renderer;

constexpr std::uint32_t kInstances = 10000U;
constexpr std::size_t kWarmupPasses = 3U;
constexpr std::size_t kSamplePasses = 15U;

/// One pass's milliseconds; negative when the draws were not one batch.
double time_pass(renderer::CommandBufferBuilder &builder) noexcept {
  const bench::Clock::time_point start = bench::Clock::now();
  builder.reset();
  for (std::uint32_t i = 0U; i < kInstances; ++i) {
    renderer::DrawCommand command{};
    // Every other draw's key is out of order, so that the sort has work.
    command.sortKey.value = i ^ 1U;
    command.entity = i;
    command.mesh.id = 42U;
    command.material.albedo = engine::math::Vec3(0.2F, 0.6F, 0.9F);
    command.material.roughness = 0.35F;
    command.material.metallic = 0.1F;
    if (!builder.submit(command)) {
      return -1.0;
    }
  }
  builder.sort_by_key();
  renderer::StaticMeshBatch batch{};
  const std::size_t batches = renderer::build_static_mesh_batches(
      builder.view(), 0U, builder.command_count(), &batch, 1U);
  const double ms = bench::ms_since(start);
  return ((batches == 1U) && (batch.count == kInstances)) ? ms : -1.0;
}

} // namespace

/// Runs the benchmark; --json-out writes its figures.
int main(int argc, char **argv) {
  const auto builder = std::make_unique<renderer::CommandBufferBuilder>();
  bench::ReferenceWork reference;
  const double before = reference.time_ms();
  std::vector<double> samples;
  for (std::size_t pass = 0U; pass < (kWarmupPasses + kSamplePasses); ++pass) {
    const double ms = time_pass(*builder);
    if (ms < 0.0) {
      std::fprintf(stderr, "FAIL: %u identical meshes were not one batch\n",
                   kInstances);
      return 2;
    }
    if (pass >= kWarmupPasses) {
      samples.push_back(ms);
    }
  }
  const double referenceMs = 0.5 * (before + reference.time_ms());
  const double ms = bench::median(samples);
  bench::Report report;
  report.add("instancing_batch_ms", ms);
  report.add("instancing_batch_cost", ms / referenceMs);
  return report.finish(argc, argv);
}
