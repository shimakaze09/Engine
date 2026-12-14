// Verifies how a pass turns one section of a mesh into a device draw
// (mesh_draw.h): an indexed mesh draws its section's run of indices, once
// or instanced, a section past the last draws the whole mesh, a mesh
// without indices draws its vertices, and the triangles each returns are
// the ones it drew. Draws of different sections of one mesh are never
// batched into one instanced draw.

#include "mesh_draw.h"

#include "engine/renderer/command_buffer_builder.h"

#include "../test_harness.h"

#include <cstdint>
#include <vector>

namespace {

namespace r = engine::renderer;

engine::tests::TestContext g_tests;

/// One device draw: its first index or vertex, count and instances.
struct Drawn final {
  bool indexed = false;
  std::int32_t first = 0;
  std::int32_t count = 0;
  std::int32_t instances = 1;

  friend bool operator==(const Drawn &, const Drawn &) = default;
};

std::vector<Drawn> g_drawn;

void record_draw(r::DeviceGeometryHandle, r::PrimitiveTopology,
                 std::int32_t first, std::int32_t count) noexcept {
  g_drawn.push_back(Drawn{false, first, count, 1});
}
void record_indexed(r::DeviceGeometryHandle, std::int32_t first,
                    std::int32_t count) noexcept {
  g_drawn.push_back(Drawn{true, first, count, 1});
}
void record_instanced(r::DeviceGeometryHandle, std::int32_t first,
                      std::int32_t count, std::int32_t instances) noexcept {
  g_drawn.push_back(Drawn{true, first, count, instances});
}

r::RenderDevice recording_device() noexcept {
  r::RenderDevice dev{};
  dev.draw = &record_draw;
  dev.draw_indexed = &record_indexed;
  dev.draw_indexed_instanced = &record_instanced;
  return dev;
}

/// A mesh of 12 indices in two sections: 9, then 3 with slot 1.
r::GpuMesh two_section_mesh() noexcept {
  r::GpuMesh mesh{};
  mesh.vertexCount = 8U;
  mesh.indexCount = 12U;
  mesh.sections[0] = engine::core::MeshAssetSection{0U, 9U, 0U};
  mesh.sections[1] = engine::core::MeshAssetSection{9U, 3U, 1U};
  mesh.sectionCount = 2U;
  return mesh;
}

/// EXPECTATION: each section draws its own run of indices, and returns
/// its triangles.
void check_sections_draw_their_runs() noexcept {
  const r::RenderDevice dev = recording_device();
  const r::GpuMesh mesh = two_section_mesh();
  g_drawn.clear();
  const std::uint32_t first = r::draw_mesh_section(&dev, mesh, 0U);
  const std::uint32_t second = r::draw_mesh_section(&dev, mesh, 1U);
  g_tests.check((first == 3U) && (second == 1U),
                "each section returns its own triangles");
  g_tests.check(
      g_drawn == std::vector<Drawn>{Drawn{true, 0, 9, 1}, Drawn{true, 9, 3, 1}},
      "each section draws its own run of indices");
}

/// EXPECTATION: a section past the last, as a command made before the
/// mesh changed under it could name, draws the whole mesh.
void check_section_past_last() noexcept {
  const r::RenderDevice dev = recording_device();
  g_drawn.clear();
  const std::uint32_t triangles =
      r::draw_mesh_section(&dev, two_section_mesh(), 5U);
  g_tests.check((triangles == 4U) &&
                    (g_drawn == std::vector<Drawn>{Drawn{true, 0, 12, 1}}),
                "a section past the last draws every index");
}

/// EXPECTATION: a mesh without indices draws its vertices, and draws
/// nothing instanced.
void check_index_less_mesh() noexcept {
  const r::RenderDevice dev = recording_device();
  r::GpuMesh mesh{};
  mesh.vertexCount = 6U;
  mesh.sections[0] = engine::core::MeshAssetSection{0U, 0U, 0U};
  mesh.sectionCount = 1U;
  g_drawn.clear();
  const std::uint32_t triangles = r::draw_mesh_section(&dev, mesh, 0U);
  const std::uint64_t instanced =
      r::draw_mesh_section_instanced(&dev, mesh, 0U, 4U);
  g_tests.check((triangles == 2U) && (instanced == 0U) &&
                    (g_drawn == std::vector<Drawn>{Drawn{false, 0, 6, 1}}),
                "an index-less mesh draws its vertices once");
}

/// EXPECTATION: an instanced draw covers its section's run, and returns
/// every instance's triangles.
void check_instanced_section() noexcept {
  const r::RenderDevice dev = recording_device();
  g_drawn.clear();
  const std::uint64_t triangles =
      r::draw_mesh_section_instanced(&dev, two_section_mesh(), 1U, 5U);
  g_tests.check((triangles == 5U) &&
                    (g_drawn == std::vector<Drawn>{Drawn{true, 9, 3, 5}}),
                "an instanced section draws its run for every instance");
}

/// EXPECTATION: draws of one mesh and material batch only within a
/// section.
void check_batches_split_by_section() noexcept {
  r::DrawCommand command{};
  command.mesh = r::MeshHandle{7U};
  const r::DrawCommand commands[] = {command, command, command};
  r::DrawCommand split[] = {command, command, command};
  split[2].section = 1U;
  r::StaticMeshBatch batches[4] = {};
  const std::size_t one = r::build_static_mesh_batches(
      r::CommandBufferView{commands, 3U}, 0U, 3U, batches, 4U);
  g_tests.check((one == 1U) && (batches[0].count == 3U),
                "three draws of one section batch together");
  const std::size_t two = r::build_static_mesh_batches(
      r::CommandBufferView{split, 3U}, 0U, 3U, batches, 4U);
  g_tests.check((two == 2U) && (batches[0].count == 2U) &&
                    (batches[1].first == 2U),
                "a draw of another section starts a batch of its own");
}

} // namespace

/// Runs this executable or test program.
int main() {
  check_sections_draw_their_runs();
  check_section_past_last();
  check_index_less_mesh();
  check_instanced_section();
  check_batches_split_by_section();
  return g_tests.finish("mesh_section_draw");
}
