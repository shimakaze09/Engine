// Declares the instance-set pass: the buffers the renderer keeps for each
// GPU instance set (instance_set.h), uploaded only when a set's content
// changes, and the per-view culling dispatches that write each set's
// instance lists and draws before the G-buffer pass draws them.

#pragma once

#include <array>
#include <cstdint>
#include <memory>

#include "instance_cull.h"

#include "engine/renderer/instance_set.h"
#include "engine/renderer/shadow_map.h"

namespace engine::renderer {

struct BackendState;
struct FrameFlushContext;

/// The first cascade's view, the first spot map's, and the first point
/// face's: a set is culled by the camera (view 0), each directional
/// cascade, each spot slot's map, and each point slot's six faces (view
/// kInstanceSetPointView + slot * 6 + face), each into its own list and
/// draw.
inline constexpr std::uint32_t kInstanceSetCascadeView = 1U;
inline constexpr std::uint32_t kInstanceSetSpotView =
    kInstanceSetCascadeView + static_cast<std::uint32_t>(kShadowCascadeCount);
inline constexpr std::uint32_t kInstanceSetPointView =
    kInstanceSetSpotView + static_cast<std::uint32_t>(kMaxSpotShadowLights);
inline constexpr std::uint32_t kInstanceSetViews =
    kInstanceSetPointView +
    (6U * static_cast<std::uint32_t>(kMaxPointShadowLights));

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
  /// For each shadow view (view - 1) and entry: whether that view's
  /// dispatch was recorded this frame, so its list holds the entry's
  /// casters.
  std::array<std::array<bool, kMaxInstanceSets>, kInstanceSetViews - 1U>
      shadowCulled = std::array<std::array<bool, kMaxInstanceSets>,
                                kInstanceSetViews - 1U>();
};

/// The pass's state: the culling program and the storage.
struct InstanceSetResources final {
  bool available = false;
  InstanceCullProgram cull{};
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

/// Whether shadow view `view`'s dispatch for entry `i` of the view's list
/// was recorded this frame; `*draw` then receives its draw.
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
/// thread; allocates no host memory.
void flush_instance_set_pass(FrameFlushContext &ctx, InstanceSetResources &pass,
                             const InstanceSetList &list) noexcept;

} // namespace engine::renderer
