// Declares the GPU instance sets a render view draws: many instances of
// one mesh and material whose model matrices live in a device buffer, culled
// per view by a compute dispatch and drawn with one indirect call, so their
// cost on the CPU does not grow with the instance count. The runtime fills
// an InstanceSetList each frame from the World's Mesh Scatters while
// renderer_draws_instance_sets() holds.

#pragma once

#include <cstddef>
#include <cstdint>

#include "engine/renderer/command_buffer_builder.h"
#include "engine/renderer/material.h"

namespace engine::renderer {

/// The most sets one view draws, and the most the renderer keeps buffers
/// for: one per Mesh Scatter the World holds.
inline constexpr std::size_t kMaxInstanceSets = 256U;

/// The most instances one set holds: every view that culls the set writes
/// its own run of a draw per instance into one buffer, and the run's start
/// travels as a float, whole only up to 2^24. A set past it is not drawn.
inline constexpr std::uint32_t kMaxInstanceSetInstances = 1U << 20U;

/// One set as the renderer draws it.
struct InstanceSetDraw final {
  /// Names the set across frames: the renderer keeps its buffers under it.
  std::uint64_t key = 0ULL;
  /// Changes whenever `instances` does: the renderer uploads a set only
  /// when its hash differs from the one it uploaded last.
  std::uint64_t contentHash = 0ULL;
  /// `count` instances of kInstanceElements vec4 elements each, world
  /// space: the four columns of the model matrix, then the instanced
  /// programs' InstanceParams (zero). The caller's; it must outlive the
  /// flush.
  const float *instances = nullptr;
  std::uint32_t count = 0U;
  MeshHandle mesh = kInvalidMeshHandle;
  /// A physically based, opaque material: the G-buffer draws the set.
  Material material{};
  std::uint32_t layers = 1U;
  bool castShadows = true;
  bool receiveShadows = true;
  /// Whether every instance's matrix draws the mesh as its mirror image
  /// (math::mirrors); an instance scales by a positive factor, so its set's
  /// entity decides for them all.
  bool mirrored = false;
};

/// A frame's sets. The array is the caller's and must outlive the flush.
struct InstanceSetList final {
  const InstanceSetDraw *sets = nullptr;
  std::size_t count = 0U;
};

/// True when the renderer draws instance sets this frame: r_instance_sets
/// is on, the device culls with compute and draws indirectly with the
/// culling programs loaded, the forward instance-list program the forward
/// path, scene captures and reflection probes draw sets with is loaded,
/// and, where the views draw the deferred path, so is the G-buffer's. While
/// it is false the runtime draws its instances as draw commands instead.
/// Main thread.
bool renderer_draws_instance_sets() noexcept;

} // namespace engine::renderer
