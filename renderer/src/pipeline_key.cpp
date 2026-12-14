// Implements the pipeline key (pipeline_key.h): the vertex input's hash,
// the key with the dynamic stencil reference left out, and the key's hash,
// each folded a field at a time so no padding byte is read.

#include "engine/renderer/pipeline_key.h"

#include "engine/core/hash.h"

#include <cstddef>
#include <initializer_list>

namespace engine::renderer {

namespace {

using core::fnv1a_64_append_u64;

template <typename Enum>
constexpr std::uint64_t enum_value(Enum value) noexcept {
  return static_cast<std::uint64_t>(value);
}

std::uint64_t fold_layout(std::uint64_t hash,
                          const VertexLayout &layout) noexcept {
  hash =
      fnv1a_64_append_u64(hash, static_cast<std::uint32_t>(layout.strideBytes));
  hash = fnv1a_64_append_u64(hash, layout.attributeCount);
  for (std::size_t i = 0U;
       (i < layout.attributeCount) && (i < kMaxVertexAttributes); ++i) {
    const VertexAttribute &attribute = layout.attributes[i];
    hash = fnv1a_64_append_u64(hash, enum_value(attribute.semantic));
    hash = fnv1a_64_append_u64(
        hash, static_cast<std::uint32_t>(attribute.componentCount));
    hash = fnv1a_64_append_u64(
        hash, static_cast<std::uint32_t>(attribute.offsetBytes));
  }
  return hash;
}

std::uint64_t fold_state(std::uint64_t hash,
                         const RenderState &state) noexcept {
  const StencilState &stencil = state.stencil;
  for (const std::uint64_t value :
       {enum_value(state.depthTest), std::uint64_t{state.depthWrite},
        enum_value(state.blend), enum_value(state.cull),
        std::uint64_t{state.colorWrite}, enum_value(stencil.test),
        std::uint64_t{stencil.reference}, std::uint64_t{stencil.readMask},
        enum_value(stencil.stencilFail), enum_value(stencil.depthFail),
        enum_value(stencil.pass)}) {
    hash = fnv1a_64_append_u64(hash, value);
  }
  return hash;
}

std::uint64_t fold_formats(std::uint64_t hash,
                           const TargetFormats &formats) noexcept {
  hash = fnv1a_64_append_u64(hash, formats.colorCount);
  for (const TextureFormat color : formats.colors) {
    hash = fnv1a_64_append_u64(hash, enum_value(color));
  }
  hash = fnv1a_64_append_u64(hash, std::uint64_t{formats.hasDepth});
  return fnv1a_64_append_u64(hash, enum_value(formats.depth));
}

} // namespace

std::uint64_t vertex_input_hash(const VertexLayout &vertex) noexcept {
  return (vertex.attributeCount == 0U)
             ? 0U
             : fold_layout(core::kFnv1a64Offset, vertex);
}

std::uint64_t instanced_input_hash(std::uint64_t vertexInput,
                                   const VertexLayout &instance) noexcept {
  return fold_layout(fnv1a_64_append_u64(core::kFnv1a64Offset, vertexInput),
                     instance);
}

PipelineKey make_pipeline_key(std::uint32_t program, std::uint64_t vertexInput,
                              PrimitiveTopology topology,
                              const RenderState &state,
                              const TargetFormats &formats) noexcept {
  PipelineKey key{program, vertexInput, topology, state, formats};
  key.state.stencil.reference = 0U;
  return key;
}

std::uint64_t pipeline_key_hash(const PipelineKey &key) noexcept {
  std::uint64_t hash = fnv1a_64_append_u64(core::kFnv1a64Offset, key.program);
  hash = fnv1a_64_append_u64(hash, key.vertexInput);
  hash = fnv1a_64_append_u64(hash, enum_value(key.topology));
  return fold_formats(fold_state(hash, key.state), key.formats);
}

} // namespace engine::renderer
