// Declares the instance-set pass: the buffers the renderer keeps for each
// GPU instance set (instance_set.h), uploaded only when a set's content
// changes, and the per-view culling dispatches that write each set's
// instance lists and draws before the G-buffer pass draws them.

#pragma once

#include <array>
#include <cstdint>
#include <memory>

#include "depth_pyramid.h"
#include "instance_cull.h"

#include "engine/renderer/instance_set.h"
#include "engine/renderer/render_view.h"
#include "engine/renderer/scene_capture.h"
#include "engine/renderer/shadow_map.h"

namespace engine::renderer {

struct BackendState;
struct FrameFlushContext;

/// The first view of each kind: a set is culled by the camera (view 0),
/// each directional cascade, each spot slot's map, each point slot's six
/// faces (view kInstanceSetPointView + slot * 6 + face), each scene
/// capture (kInstanceSetCaptureView + capture) and the reflection probe
/// baking this frame (kInstanceSetProbeView; one bakes a frame, its six
/// faces sharing the list), each into its own list and draw; and the
/// camera's two-phase occlusion lists: what its first phase found behind
/// last frame's depth (kInstanceSetOccludedView, which no pass draws) and
/// what its second phase found no longer hidden (kInstanceSetRevealedView).
inline constexpr std::uint32_t kInstanceSetCascadeView = 1U;
inline constexpr std::uint32_t kInstanceSetSpotView =
    kInstanceSetCascadeView + static_cast<std::uint32_t>(kShadowCascadeCount);
inline constexpr std::uint32_t kInstanceSetPointView =
    kInstanceSetSpotView + static_cast<std::uint32_t>(kMaxSpotShadowLights);
inline constexpr std::uint32_t kInstanceSetCaptureView =
    kInstanceSetPointView +
    (6U * static_cast<std::uint32_t>(kMaxPointShadowLights));
inline constexpr std::uint32_t kInstanceSetProbeView =
    kInstanceSetCaptureView + static_cast<std::uint32_t>(kMaxSceneCaptures);
inline constexpr std::uint32_t kInstanceSetOccludedView =
    kInstanceSetProbeView + 1U;
inline constexpr std::uint32_t kInstanceSetRevealedView =
    kInstanceSetOccludedView + 1U;
inline constexpr std::uint32_t kInstanceSetViews =
    kInstanceSetRevealedView + 1U;

static_assert(kMaxInstanceSetInstances <= kMaxInstanceCullValue,
              "a full set's count travels as a float uniform held whole");

/// One set's buffers, kept across frames under its key.
struct InstanceSetSlot final {
  std::uint64_t key = 0ULL;
  std::uint64_t contentHash = 0ULL;
  DeviceStorageBufferHandle instances{};
  /// A list of up to `capacity` instances per view, each view's own, so no
  /// dispatch overwrites what another view's draw reads (instance_list.sh).
  DeviceStorageBufferHandle words{};
  /// A draw per view, in view order.
  DeviceStorageBufferHandle arguments{};
  /// Instances the buffers hold room for.
  std::uint32_t capacity = 0U;
  /// Whether the lists' counters were zeroed since the buffers were made.
  bool countersCleared = false;
  /// Views prepared since a list last named this set; at
  /// kInstanceSetIdleViews its buffers are released.
  std::uint32_t idleViews = 0U;
  bool used = false;
};

/// The slots, and what the G-buffer draws for the view being drawn:
/// allocated once when the pass starts, since it outgrows the space a
/// frame pass set keeps for every pass's state.
struct InstanceSetStorage final {
  std::array<InstanceSetSlot, kMaxInstanceSets> slots =
      std::array<InstanceSetSlot, kMaxInstanceSets>();
  /// For each entry of the current view's list: its culled draw, valid
  /// (instanceCount above zero) only when the dispatch was recorded.
  std::array<InstanceCullDraw, kMaxInstanceSets> viewDraws =
      std::array<InstanceCullDraw, kMaxInstanceSets>();
  std::size_t viewCount = 0U;
  /// For each view past the camera's (view - 1) and entry: whether that
  /// view's dispatch was recorded this frame, so its list holds what the
  /// view draws of the entry.
  std::array<std::array<bool, kMaxInstanceSets>, kInstanceSetViews - 1U>
      shadowCulled = std::array<std::array<bool, kMaxInstanceSets>,
                                kInstanceSetViews - 1U>();
  /// For each entry of the list the probe view culled: its draw, valid
  /// (instanceCount above zero) only when that dispatch was recorded. The
  /// probe bakes before the camera's culls, so it keeps draws of its own.
  std::array<InstanceCullDraw, kMaxInstanceSets> probeDraws =
      std::array<InstanceCullDraw, kMaxInstanceSets>();
  std::size_t probeCount = 0U;
  /// For each entry of the current view's list whose camera cull tested
  /// last frame's depth: its second phase's draw (kInstanceSetRevealedView),
  /// valid (instanceCount above zero) once the reveal is recorded; and
  /// whether any entry's first phase tested that depth.
  std::array<InstanceCullDraw, kMaxInstanceSets> revealDraws =
      std::array<InstanceCullDraw, kMaxInstanceSets>();
  bool revealPending = false;
  /// Each render view's depth pyramid, the camera's occluder for its next
  /// frame and for its second phase.
  std::array<DepthPyramidView, kMaxRenderViews> pyramids =
      std::array<DepthPyramidView, kMaxRenderViews>();
};

/// The pass's state: the culling and depth pyramid programs and the
/// storage.
struct InstanceSetResources final {
  bool available = false;
  InstanceCullProgram cull{};
  DepthPyramidProgram pyramid{};
  std::unique_ptr<InstanceSetStorage> storage{};
  /// Whether a skipped set has been reported this session.
  bool warnedSkipped = false;
};

/// Views a set may go unnamed before its buffers are released: the game
/// and the Scene view each prepare once a frame, so this is two frames.
inline constexpr std::uint32_t kInstanceSetIdleViews = 4U;

/// Loads the culling program. Soft-fail: without compute and indirect
/// draws the pass is unavailable and the runtime draws its instances as
/// commands. Render thread.
bool init_instance_set_pass(InstanceSetResources &pass,
                            const RenderDevice *dev) noexcept;

/// Re-reads the program after a shader reload.
bool resolve_instance_set_pass(InstanceSetResources &pass,
                               const RenderDevice *dev) noexcept;

/// Releases every slot's buffers and the program.
void release_instance_set_pass(InstanceSetResources &pass,
                               const RenderDevice *dev) noexcept;

/// The instance-set row's state, or null when the row is unavailable.
const InstanceSetResources *
engine_instance_sets(const BackendState &backend) noexcept;

/// Records, for each set the camera culled this view that casts shadows on
/// one of `lightLayers`, the culling dispatches of shadow view `view`
/// against `frustum`, outside any target, before the view's tile is bound.
/// Returns whether that view draws the sets, which is then also whether
/// it skips kPassSetInstance draws; false when the pass is unavailable or
/// the view drew no sets.
bool record_instance_set_shadow_view(FrameFlushContext &ctx,
                                     const InstanceSetResources &pass,
                                     std::uint32_t view,
                                     std::uint32_t lightLayers,
                                     const math::Frustum &frustum) noexcept;

/// Records, for each set the camera culled this view that is on one of
/// `layers`, the culling dispatches of scene capture view `view` against
/// `frustum`, outside any target, before that view's target is bound.
/// Returns whether the view draws the sets; false when the pass is
/// unavailable, the view is not a capture's, or the camera drew no sets.
bool record_instance_set_offscreen_view(FrameFlushContext &ctx,
                                        const InstanceSetResources &pass,
                                        std::uint32_t view,
                                        std::uint32_t layers,
                                        const math::Frustum &frustum) noexcept;

/// Uploads the changed sets of `list` and records the probe view's culls
/// of each on one of `layers` against `frustum`, outside any target,
/// without the camera: the probe bakes before the camera's culls run.
/// Returns whether the probe view draws sets; false when the pass is
/// unavailable or `list` has none.
bool record_instance_set_probe_view(const RenderDevice *dev,
                                    const GpuMeshRegistry *registry,
                                    const InstanceSetResources &pass,
                                    const InstanceSetList &list,
                                    std::uint32_t layers,
                                    const math::Frustum &frustum) noexcept;

/// Whether view `view`'s dispatch for entry `i` of the view's list was
/// recorded this frame; `*draw` then receives its draw. Any view past the
/// camera's.
bool instance_set_shadow_draw(const InstanceSetResources &pass,
                              std::uint32_t view, std::size_t i,
                              InstanceCullDraw *draw) noexcept;

/// Whether `list` holds a set to draw.
bool instance_set_list_draws(const InstanceSetList *list) noexcept;

/// Uploads the sets of `list` whose content changed, then records each
/// visible set's culling dispatch against the view's frustum, before any
/// target of the view's G-buffer is bound. A set on none of the view's
/// layers, or on an overlay layer, is not culled and so not drawn. A set
/// past kMaxInstanceSetInstances, one the slots cannot hold, or one whose
/// buffers the device refuses is skipped with one warning a session. Render
/// thread; allocates no host memory. While r_instance_occlusion is on and
/// the view built a depth pyramid last frame, each set's cull is the
/// first phase of the two-phase occlusion cull: it also sets aside the
/// instances that pyramid hides (record_instance_cull), for
/// reveal_instance_sets to test again, counted in
/// RendererFrameStats::instanceSetOccludedCulls.
void flush_instance_set_pass(FrameFlushContext &ctx, InstanceSetResources &pass,
                             const InstanceSetList &list) noexcept;

} // namespace engine::renderer
