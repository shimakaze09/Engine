// Declares GPU instance culling: the engine's culling dispatch
// (instance_cull.cs.sc), which tests each instance of a GPU-resident set
// against a view's frustum and appends the ones it keeps to the view's
// list (instance_list.sh), the dispatch that turns the list into the
// view's one indirect draw (instance_list_args.cs.sc), and the draw whose
// vertex stage fetches each instance through the list
// (instance_list_fetch.sh). None costs the CPU anything per instance, so
// a set's CPU cost does not grow with it.

#pragma once

#include "engine/core/mesh_asset.h"
#include "engine/math/frustum.h"
#include "engine/math/vec3.h"
#include "engine/renderer/render_device.h"
#include "engine/renderer/shader_system.h"

#include <cstdint>

namespace engine::renderer {

/// The culling, list-to-draw and counter-clearing dispatches' programs
/// and their parameters. Every parameter is REQUIRED.
struct InstanceCullProgram final {
  bool available = false;
  ShaderProgramHandle shader{};
  ShaderProgramHandle argsShader{};
  ShaderProgramHandle clearShader{};
  DeviceProgramHandle program{};
  DeviceProgramHandle argsProgram{};
  DeviceProgramHandle clearProgram{};
  ShaderParam planes{};
  ShaderParam center{};
  ShaderParam extents{};
  ShaderParam draw{};
  ShaderParam list{};
  ShaderParam argsDraw{};
  ShaderParam argsList{};
  ShaderParam clearList{};
};

/// Loads the programs and resolves their parameters. Soft-fail: a device
/// without indirect draws or a missing piece leaves it unavailable, logs
/// why and returns false. Main thread.
bool init_instance_cull(InstanceCullProgram &cull,
                        const RenderDevice *dev) noexcept;

/// Re-reads the programs and their parameters after a shader reload;
/// false, with the programs unavailable, when one is gone.
bool resolve_instance_cull(InstanceCullProgram &cull,
                           const RenderDevice *dev) noexcept;

/// Destroys the programs.
void release_instance_cull(InstanceCullProgram &cull,
                           const RenderDevice *dev) noexcept;

/// The largest instance count, capacity, index run or first index a culled
/// draw takes: 2^24, past which a float uniform no longer holds a whole
/// number.
inline constexpr std::uint32_t kMaxInstanceCullValue = 1U << 24U;

/// The counter words a set's lists open with: one per view, rounded up to
/// whole elements (instance_list.sh).
constexpr std::uint32_t instance_list_counter_words(std::uint32_t views) {
  return (views + 3U) & ~3U;
}

/// The GpuWords elements a set culled by `views` views of up to
/// `capacity` instances needs: the counters, then a list of `capacity`
/// indices per view, four words an element.
constexpr std::uint32_t instance_list_elements(std::uint32_t views,
                                               std::uint32_t capacity) {
  return (instance_list_counter_words(views) / 4U) +
         ((views * capacity + 3U) / 4U);
}

/// One view's cull and draw of a mesh section over a GPU instance set:
/// the set (an Instances buffer of `instanceCount` instances), its lists
/// (a GpuWords buffer of instance_list_elements(views, capacity)), its
/// draws (an IndirectArgs buffer of a draw per view), the view the cull
/// appends to and draws, the section's run of indices, and the mesh's
/// local bounds every instance is culled by. `instanceCount` is at most
/// `capacity`, which, the run and the first index each fit
/// kMaxInstanceCullValue.
struct InstanceCullDraw final {
  DeviceStorageBufferHandle instances{};
  DeviceStorageBufferHandle words{};
  DeviceStorageBufferHandle arguments{};
  std::uint32_t instanceCount = 0U;
  std::uint32_t capacity = 0U;
  std::uint32_t views = 0U;
  std::uint32_t view = 0U;
  core::MeshAssetSection section{};
  math::Vec3 boundsCenter{};
  math::Vec3 boundsHalfExtents{};
};

/// Records the dispatch zeroing the `views` counters of a new set's
/// `words`, whose contents are undefined until written; the list-to-draw
/// dispatch keeps them zero after. Record it before the set's first cull.
/// False, recording nothing, while the programs are unavailable. Render
/// thread; allocates nothing.
bool record_instance_list_clear(const RenderDevice *dev,
                                const InstanceCullProgram &cull,
                                DeviceStorageBufferHandle words,
                                std::uint32_t views) noexcept;

/// Records the dispatches appending each of `draw`'s instances whose
/// bounds reach inside every plane of `frustum` (the test
/// math::frustum_excludes_box makes) to the view's list, then writing the
/// view's draw and zeroing its counter. Record them outside a pass's
/// target, before the draw that reads them, once a frame a view. False,
/// recording nothing, while the programs are unavailable or `draw` is out
/// of range. Render thread; allocates nothing.
bool record_instance_cull(const RenderDevice *dev,
                          const InstanceCullProgram &cull,
                          const InstanceCullDraw &draw,
                          const math::Frustum &frustum) noexcept;

/// The stage units a list program reads the set's instances and its list
/// on (instance_list_fetch.sh): 14 and 15 for the G-buffer and shadow
/// programs, 5 and 6 for a forward one, whose image-based light samples
/// from 14 and 15 (texture_units.h).
struct ListedUnits final {
  std::uint32_t instances = 14U;
  std::uint32_t words = 15U;
};
inline constexpr ListedUnits kForwardListedUnits{5U, 6U};

/// Draws `draw`'s section of `geometry` once for every instance the
/// view's last cull kept, in one draw_indexed_indirect call, with the
/// bound program, whose vertex stage reads the set through
/// instance_list_fetch.sh on `units`, and state. `list` is that program's
/// u_instanceList. Render thread.
void draw_listed_instances(const RenderDevice *dev,
                           DeviceGeometryHandle geometry,
                           const InstanceCullDraw &draw, ShaderParam list,
                           ListedUnits units = ListedUnits{}) noexcept;

} // namespace engine::renderer
