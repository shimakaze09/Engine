// Declares GPU instance culling: the engine's culling dispatch
// (instance_cull.cs.sc), which tests each instance of a GPU-resident set
// against a view's frustum and writes it an indirect draw of one instance
// or none, and the one call that draws the survivors. Neither costs the
// CPU anything per instance, so a set's CPU cost does not grow with it.

#pragma once

#include "engine/core/mesh_asset.h"
#include "engine/math/frustum.h"
#include "engine/math/vec3.h"
#include "engine/renderer/render_device.h"
#include "engine/renderer/shader_system.h"

#include <cstdint>

namespace engine::renderer {

/// The culling dispatch's program and its parameters. Every parameter is
/// REQUIRED.
struct InstanceCullProgram final {
  bool available = false;
  ShaderProgramHandle shader{};
  DeviceProgramHandle program{};
  ShaderParam planes{};
  ShaderParam center{};
  ShaderParam extents{};
  ShaderParam draw{};
};

/// Loads the program and resolves its parameters. Soft-fail: a device
/// without indirect draws or a missing piece leaves it unavailable, logs
/// why and returns false. Main thread.
bool init_instance_cull(InstanceCullProgram &cull,
                        const RenderDevice *dev) noexcept;

/// Re-reads the program and its parameters after a shader reload; false,
/// with the program unavailable, when one is gone.
bool resolve_instance_cull(InstanceCullProgram &cull,
                           const RenderDevice *dev) noexcept;

/// Destroys the program.
void release_instance_cull(InstanceCullProgram &cull,
                           const RenderDevice *dev) noexcept;

/// One mesh section drawn over a GPU instance set: the set (an Instances
/// buffer of `instanceCount` instances), the arguments the dispatch
/// writes (an IndirectArgs buffer of a draw per instance, from draw
/// `firstDraw` on, so views culling one set write disjoint runs of one
/// buffer), the section's run of indices, and the mesh's local bounds
/// every instance is culled by. The run, the count and `firstDraw` plus
/// the count each fit 2^24, the range a float uniform carries whole.
struct InstanceCullDraw final {
  DeviceStorageBufferHandle instances{};
  DeviceStorageBufferHandle arguments{};
  std::uint32_t instanceCount = 0U;
  std::uint32_t firstDraw = 0U;
  core::MeshAssetSection section{};
  math::Vec3 boundsCenter{};
  math::Vec3 boundsHalfExtents{};
};

/// The largest instance count, index run or first index a culled draw
/// takes: 2^24, past which a float uniform no longer holds a whole number.
inline constexpr std::uint32_t kMaxInstanceCullValue = 1U << 24U;

/// Records the dispatch writing `draw`'s arguments, each instance kept
/// while its bounds reach inside every plane of `frustum` (the test
/// math::frustum_excludes_box makes). Record it outside a pass's target,
/// before the draws that read it. False, recording nothing, while the
/// program is unavailable or `draw` is out of range. Render thread;
/// allocates nothing.
bool record_instance_cull(const RenderDevice *dev,
                          const InstanceCullProgram &cull,
                          const InstanceCullDraw &draw,
                          const math::Frustum &frustum) noexcept;

/// Draws `draw`'s section of `geometry` for every instance the last
/// dispatch kept, in one draw_instances_indirect call reading its run of
/// draws, with the bound program and state. Render thread.
void draw_culled_instances(const RenderDevice *dev,
                           DeviceGeometryHandle geometry,
                           const InstanceCullDraw &draw) noexcept;

} // namespace engine::renderer
