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

namespace engine::renderer {

struct BackendState;
struct FrameFlushContext;

/// One set's buffers, kept across frames under its key.
struct InstanceSetSlot final {
  std::uint64_t key = 0ULL;
  std::uint64_t contentHash = 0ULL;
  DeviceStorageBufferHandle instances{};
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

/// Whether `list` holds a set to draw.
bool instance_set_list_draws(const InstanceSetList *list) noexcept;

/// Uploads the sets of `list` whose content changed, then records each
/// visible set's culling dispatch against the view's frustum, before any
/// target of the view's G-buffer is bound. A set on none of the view's
/// layers, or on an overlay layer, is not culled and so not drawn. A set
/// the slots cannot hold, or whose buffers the device refuses, is skipped
/// with one warning a session. Render thread; allocates no host memory.
void flush_instance_set_pass(FrameFlushContext &ctx, InstanceSetResources &pass,
                             const InstanceSetList &list) noexcept;

} // namespace engine::renderer
