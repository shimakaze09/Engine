// Declares the key a render backend builds and caches pipeline objects by.
// Vulkan, Direct3D 12, Metal and the SDL3 GPU API compile the program, the
// vertex input, the primitive topology, the depth, stencil, blend and cull
// state, and the formats of the target into one immutable pipeline before
// a draw may use it, and look a draw's pipeline up by everything that went
// into it. The key is that lookup: two draws with equal keys share one
// pipeline. Deriving it from the device's own records of each bind keeps
// it equal to what the pass declared, since a bind asserts its declared
// formats (pass_target.h).

#pragma once

#include "engine/renderer/render_device.h"

#include <cstdint>

namespace engine::renderer {

/// What one pipeline object is built from. `program` is the bound
/// program's handle value; `vertexInput` is vertex_input_hash, or
/// instanced_input_hash, of the streams the draw reads; `formats` are the bound
/// target's, and none for the back buffer, whose formats the swapchain sets.
/// The viewport, the scissor and the stencil reference are dynamic state on
/// every backend that builds pipelines and are left out: make_pipeline_key
/// clears the reference.
struct PipelineKey final {
  std::uint32_t program = 0U;
  std::uint64_t vertexInput = 0U;
  PrimitiveTopology topology = PrimitiveTopology::Triangles;
  RenderState state{};
  TargetFormats formats{};

  friend bool operator==(const PipelineKey &, const PipelineKey &) = default;
};

/// The vertex input of a draw reading a geometry whose per-vertex stream
/// `vertex` describes. Equal layouts give equal values; 0 only for no
/// attributes (an attribute-less fullscreen draw). Cannot fail.
std::uint64_t vertex_input_hash(const VertexLayout &vertex) noexcept;

/// The vertex input of an instanced draw: `vertexInput`, the geometry's
/// vertex_input_hash, with the per-instance stream `instance` describes
/// folded in. Cannot fail.
std::uint64_t instanced_input_hash(std::uint64_t vertexInput,
                                   const VertexLayout &instance) noexcept;

/// The key of a draw of `program` reading `vertexInput` as `topology`, with
/// `state`, into a target made with `formats`, without the stencil
/// reference. Cannot fail.
PipelineKey make_pipeline_key(std::uint32_t program, std::uint64_t vertexInput,
                              PrimitiveTopology topology,
                              const RenderState &state,
                              const TargetFormats &formats) noexcept;

/// A 64-bit hash folding every field of `key` in, one value at a time
/// (core::fnv1a_64_append_u64), so it is the same on every platform and
/// build and never reads padding. Equal keys hash equal. Cannot fail; no
/// allocation.
std::uint64_t pipeline_key_hash(const PipelineKey &key) noexcept;

} // namespace engine::renderer
