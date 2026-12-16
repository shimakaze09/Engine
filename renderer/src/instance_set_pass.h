// Declares the instance-set pass: the buffers the renderer keeps for each
// GPU instance set (instance_set.h), uploaded only when a set's content
// changes, and the per-view culling dispatch that writes each set's draw
// arguments before the G-buffer pass draws them.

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

/// The views that cull a set, each into its own run of the set's draws:
/// the camera (run 0), then the directional cascades (run 1 + cascade).
inline constexpr std::uint32_t kInstanceSetViews = 1U + kShadowCascadeCount;

static_assert(kInstanceSetViews * kMaxInstanceSetInstances <=
                  kMaxInstanceCullValue,
              "every view's run of a full set must start where a float "
              "uniform holds it whole");

/// The first draw of `view`'s run in a set's arguments holding `capacity`
/// draws a run.
constexpr std::uint32_t instance_set_first_draw(std::uint32_t view,
                                                std::uint32_t capacity) {
  return view * capacity;
}

/// One set's buffers, kept across frames under its key.
struct InstanceSetSlot final {
  std::uint64_t key = 0ULL;
  std::uint64_t contentHash = 0ULL;
  DeviceStorageBufferHandle instances{};
  /// kInstanceSetViews runs of `capacity` draws, one a view: the camera's
  /// first, then each directional cascade's, so no dispatch overwrites
  /// what another view's draw reads.
  DeviceStorageBufferHandle arguments{};
  /// Instances the buffers hold room for.
  std::uint32_t capacity = 0U;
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
  /// For each entry the camera culled: its slot, for its cascade buffers.
  std::array<std::uint16_t, kMaxInstanceSets> viewSlots =
      std::array<std::uint16_t, kMaxInstanceSets>();
  /// For each cascade and entry: its culled caster draw, valid only when
  /// that cascade's dispatch was recorded.
  std::array<std::array<InstanceCullDraw, kMaxInstanceSets>,
             kShadowCascadeCount>
      cascadeDraws = std::array<std::array<InstanceCullDraw, kMaxInstanceSets>,
                                kShadowCascadeCount>();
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
/// one of `lightLayers`, a culling dispatch per cascade against the
/// cascade's caster frustum (`lightViewProjections`), before any cascade
/// tile is bound. Returns whether the cascades draw the sets, which is
/// then also whether they skip kPassSetInstance draws; false when the pass
/// is unavailable or the view drew no sets.
bool record_instance_set_cascades(
    FrameFlushContext &ctx, const InstanceSetResources &pass,
    std::uint32_t lightLayers,
    const std::array<math::Mat4, kShadowCascadeCount>
        &lightViewProjections) noexcept;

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
