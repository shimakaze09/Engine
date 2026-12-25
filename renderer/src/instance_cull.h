// Declares GPU instance culling: the engine's culling dispatch
// (instance_cull.cs.sc), which tests each instance of a GPU-resident set
// against a view's frustum and appends the ones it keeps to the view's
// list (instance_list.sh), the dispatch that turns the list into the
// view's one indirect draw (instance_list_args.cs.sc), and the draw whose
// vertex stage fetches each instance through the list
// (instance_list_fetch.sh). The culling dispatch may also drop the
// instances a view's depth pyramid holds behind what it drew
// (instance_cull_occlusion.cs.sc). None costs the CPU anything per
// instance, so a set's CPU cost does not grow with it.

#pragma once

#include "engine/core/mesh_asset.h"
#include "engine/math/frustum.h"
#include "engine/math/mat4.h"
#include "engine/math/vec3.h"
#include "engine/renderer/render_device.h"
#include "engine/renderer/shader_system.h"

#include <cstdint>

namespace engine::renderer {

/// The parameters a dispatch reads a depth pyramid through
/// (instance_occlusion.sh).
struct PyramidParams final {
  ShaderParam pyramid{};
  ShaderParam viewProjection{};
  ShaderParam depth{};
  ShaderParam clip{};
};

/// The two phases of occlusion culling and their parameters: the culling
/// dispatch that also tests last frame's depth pyramid, setting aside
/// what it hides (instance_cull_occlusion.cs.sc), and the dispatch that
/// tests what was set aside again against this frame's
/// (instance_reveal.cs.sc). Optional, and available only together:
/// without them every cull tests the frustum only.
struct InstanceOcclusionProgram final {
  bool available = false;
  ShaderProgramHandle shader{};
  ShaderProgramHandle revealShader{};
  DeviceProgramHandle program{};
  DeviceProgramHandle revealProgram{};
  ShaderParam planes{};
  ShaderParam center{};
  ShaderParam extents{};
  ShaderParam draw{};
  ShaderParam list{};
  ShaderParam occludedList{};
  PyramidParams pyramid{};
  ShaderParam revealCenter{};
  ShaderParam revealExtents{};
  ShaderParam revealList{};
  ShaderParam revealOccludedList{};
  PyramidParams revealPyramid{};
};

/// The culling, list-to-draw and counter-clearing dispatches' programs
/// and their parameters. Every parameter of the three is REQUIRED; the
/// occlusion program is not.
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
  InstanceOcclusionProgram occlusion{};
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
/// appends to and draws, the section's run of indices, the mesh's local
/// bounds every instance is culled by, and whether the instances are its
/// mirror image (InstanceSetDraw::mirrored). `instanceCount` is at most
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
  bool mirrored = false;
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

/// A view's depth pyramid (depth_pyramid.h) as the culling dispatch tests
/// instances against it: the pyramid, each texel the farthest depth
/// beneath it, its levels (the last 1 x 1), its level 0 size in texels,
/// spanning the whole view, the view-projection its depth was drawn with,
/// and the device's clip-depth and texture-row conventions
/// (RenderDeviceCaps); and the view whose list collects what the test
/// hides, for the reveal to test again, never the culled view itself.
struct InstanceOcclusion final {
  DeviceTextureHandle pyramid{};
  std::uint32_t occludedView = 0U;
  std::int32_t levels = 0;
  std::int32_t width = 0;
  std::int32_t height = 0;
  math::Mat4 viewProjection{};
  bool depthZeroToOne = false;
  bool originBottomLeft = true;
};

/// Records the dispatches appending each of `draw`'s instances whose
/// bounds reach inside every plane of `frustum` (the test
/// math::frustum_excludes_box makes) to the view's list, then writing the
/// view's draw and zeroing its counter. With `occlusion`, and the
/// occlusion programs available, an instance whose bounds lie wholly
/// behind the pyramid's depth is not kept but appended to the occluded
/// view's list instead (instance_occlusion.sh), for
/// record_instance_reveal; without either the frustum alone decides. Record
/// them outside a pass's target, before the draw that reads them, once a frame
/// a view. False, recording nothing, while the programs are unavailable or
/// `draw` is out of range. Render thread; allocates nothing.
bool record_instance_cull(
    const RenderDevice *dev, const InstanceCullProgram &cull,
    const InstanceCullDraw &draw, const math::Frustum &frustum,
    const InstanceOcclusion *occlusion = nullptr) noexcept;

/// Whether record_instance_cull of `draw` tests `occlusion`: the
/// occlusion programs are available, the pyramid is valid, with a level
/// and a nonzero size, and its occluded view is another of `draw`'s.
bool instance_cull_occludes(const InstanceCullProgram &cull,
                            const InstanceCullDraw &draw,
                            const InstanceOcclusion *occlusion) noexcept;

/// Records the second phase for `draw`'s view, after an occluding
/// record_instance_cull of the same set and the pyramid's rebuild: the
/// dispatch testing each instance the first phase set aside in
/// `occlusion`'s occluded view against `occlusion`'s pyramid and
/// appending each one no longer hidden to `draw.view`'s list, then that
/// view's draw, and the zeroing of the occluded view's counter. Record
/// them outside a pass's target, before the draw that reads them. False,
/// recording nothing, while the occlusion programs are unavailable or the
/// draw or pyramid is out of range. Render thread; allocates nothing.
bool record_instance_reveal(const RenderDevice *dev,
                            const InstanceCullProgram &cull,
                            const InstanceCullDraw &draw,
                            const InstanceOcclusion &occlusion) noexcept;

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
