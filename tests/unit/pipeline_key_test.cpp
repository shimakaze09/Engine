// Verifies the pipeline key (pipeline_key.h): equal draws make equal keys
// with equal hashes; a change of program, vertex input, topology, any part
// of the render state a pipeline bakes in, or the target's formats makes
// another key; the stencil reference, dynamic state on every backend that
// builds pipelines, does not; and the hash is the same value on every
// platform, so a cache keyed by it agrees across builds.

#include "engine/renderer/pipeline_key.h"

#include "../test_harness.h"

#include <cstdint>

namespace {

namespace r = engine::renderer;

engine::tests::TestContext g_tests;

/// A position and colour stream, as the debug-line program reads.
r::VertexLayout line_layout() noexcept {
  r::VertexLayout layout{};
  layout.strideBytes = 28;
  layout.attributeCount = 2U;
  layout.attributes[0] = {r::VertexSemantic::Position, 3, 0};
  layout.attributes[1] = {r::VertexSemantic::Color, 4, 12};
  return layout;
}

/// The four columns of a per-instance model matrix.
r::VertexLayout instance_layout() noexcept {
  r::VertexLayout layout{};
  layout.strideBytes = 64;
  layout.attributeCount = 4U;
  layout.attributes[0] = {r::VertexSemantic::InstanceModel0, 4, 0};
  layout.attributes[1] = {r::VertexSemantic::InstanceModel1, 4, 16};
  layout.attributes[2] = {r::VertexSemantic::InstanceModel2, 4, 32};
  layout.attributes[3] = {r::VertexSemantic::InstanceModel3, 4, 48};
  return layout;
}

constexpr r::RenderState kState{r::DepthTest::Less, true, r::BlendMode::Alpha,
                                r::CullMode::Back};
constexpr r::TargetFormats kFormats{.colorCount = 1U,
                                    .colors = {r::TextureFormat::RGBA16F},
                                    .hasDepth = true,
                                    .depth = r::TextureFormat::Depth24};

r::PipelineKey base_key() noexcept {
  return r::make_pipeline_key(3U, r::vertex_input_hash(line_layout()),
                              r::PrimitiveTopology::Lines, kState, kFormats);
}

/// Whether `key` differs from base_key, and its hash from base_key's.
bool differs(const r::PipelineKey &key) noexcept {
  return !(key == base_key()) &&
         (r::pipeline_key_hash(key) != r::pipeline_key_hash(base_key()));
}

/// EXPECTATION: equal draws make equal keys and equal hashes.
void check_equal_draws() noexcept {
  g_tests.check(base_key() == base_key(), "equal draws make equal keys");
  g_tests.check(r::pipeline_key_hash(base_key()) ==
                    r::pipeline_key_hash(base_key()),
                "and equal hashes");
}

/// EXPECTATION: each part a pipeline bakes in makes another key.
void check_each_part_counts() noexcept {
  r::PipelineKey key = base_key();
  key.program = 4U;
  g_tests.check(differs(key), "another program");
  key = base_key();
  key.vertexInput = r::instanced_input_hash(key.vertexInput, instance_layout());
  g_tests.check(differs(key), "another vertex input");
  key = base_key();
  key.topology = r::PrimitiveTopology::Triangles;
  g_tests.check(differs(key), "another topology");
  key = base_key();
  key.state.depthTest = r::DepthTest::LessEqual;
  g_tests.check(differs(key), "another depth test");
  key = base_key();
  key.state.depthWrite = false;
  g_tests.check(differs(key), "no depth write");
  key = base_key();
  key.state.blend = r::BlendMode::Disabled;
  g_tests.check(differs(key), "another blend");
  key = base_key();
  key.state.cull = r::CullMode::None;
  g_tests.check(differs(key), "another cull");
  key = base_key();
  key.state.colorWrite = false;
  g_tests.check(differs(key), "no colour write");
  key = base_key();
  key.state.stencil.test = r::StencilTest::Equal;
  g_tests.check(differs(key), "another stencil test");
  key = base_key();
  key.formats.colors[0] = r::TextureFormat::RGBA8;
  g_tests.check(differs(key), "another colour format");
  key = base_key();
  key.formats.hasDepth = false;
  g_tests.check(differs(key), "no depth attachment");
}

/// EXPECTATION: the stencil reference is left out of the key.
void check_stencil_reference_is_dynamic() noexcept {
  r::RenderState referenced = kState;
  referenced.stencil.reference = 7U;
  const r::PipelineKey key =
      r::make_pipeline_key(3U, r::vertex_input_hash(line_layout()),
                           r::PrimitiveTopology::Lines, referenced, kFormats);
  g_tests.check((key == base_key()) && (r::pipeline_key_hash(key) ==
                                        r::pipeline_key_hash(base_key())),
                "the stencil reference makes no other key");
}

/// EXPECTATION: the vertex input is 0 only without attributes, follows
/// every field of a layout, and an instance stream changes it.
void check_vertex_input() noexcept {
  g_tests.check(r::vertex_input_hash(r::VertexLayout{}) == 0U,
                "an attribute-less draw reads no input");
  const std::uint64_t lines = r::vertex_input_hash(line_layout());
  g_tests.check(lines != 0U, "a stream with attributes has an input");
  r::VertexLayout moved = line_layout();
  moved.attributes[1].offsetBytes = 16;
  moved.strideBytes = 32;
  g_tests.check(r::vertex_input_hash(moved) != lines,
                "another offset and stride is another input");
  r::VertexLayout renamed = line_layout();
  renamed.attributes[1].semantic = r::VertexSemantic::TexCoord0;
  g_tests.check(r::vertex_input_hash(renamed) != lines,
                "another semantic is another input");
  const std::uint64_t instanced =
      r::instanced_input_hash(lines, instance_layout());
  g_tests.check(
      (instanced != lines) &&
          (instanced == r::instanced_input_hash(lines, instance_layout())),
      "an instance stream is folded in, the same each time");
}

/// EXPECTATION: the hashes are the values the field-by-field fold gives
/// on every platform: computed once from the definition, they hold on
/// every CI lane.
void check_hash_is_portable() noexcept {
  g_tests.check(r::vertex_input_hash(line_layout()) == 0xC1AB4BFCF4F04A1DULL,
                "the vertex input hash is the same everywhere");
  g_tests.check(r::instanced_input_hash(r::vertex_input_hash(line_layout()),
                                        instance_layout()) ==
                    0x73318C96455D1128ULL,
                "the instanced input hash is the same everywhere");
  g_tests.check(r::pipeline_key_hash(base_key()) == 0x738C86A34C5C2B76ULL,
                "the key hash is the same everywhere");
}

} // namespace

/// Runs this executable or test program.
int main() {
  check_equal_draws();
  check_each_part_counts();
  check_stencil_reference_is_dynamic();
  check_vertex_input();
  check_hash_is_portable();
  return g_tests.finish("pipeline_key");
}
