// Implements the second phase of the camera's two-phase instance
// occlusion cull declared in instance_set_reveal.h.

#include "instance_set_reveal.h"

#include "command_buffer_context.h"
#include "command_buffer_flush_internal.h"
#include "depth_pyramid.h"
#include "instance_cull.h"
#include "instance_set_pass.h"

#include "engine/renderer/command_buffer.h"

namespace engine::renderer {

namespace {

/// The set pass's state while the view's camera culls in two phases. Its
/// storage, which the pass fills each frame, is written through it.
const InstanceSetResources *
revealing_sets(const FrameFlushContext &ctx) noexcept {
  const InstanceSetResources *sets = engine_instance_sets(ctx.backend);
  const InstanceSetList *list =
      (ctx.viewDesc != nullptr) ? ctx.viewDesc->instanceSets : nullptr;
  if ((sets == nullptr) || (sets->storage == nullptr) ||
      !sets->pyramid.available || !instance_set_list_draws(list) ||
      (ctx.backend.currentView >= kMaxRenderViews) ||
      !ctx.backend.cvars.instanceOcclusion.get_bool(true) ||
      !renderer_draws_instance_sets()) {
    return nullptr;
  }
  return sets;
}

/// Clears the counters of a set whose second phase was not recorded, so
/// the instances its first phase set aside are not carried into the next
/// frame. Every other view's counter is zero between the frame's
/// dispatches, so clearing them all leaves only that list emptied.
void drop_set_aside(const FrameFlushContext &ctx,
                    const InstanceSetResources &sets,
                    const InstanceCullDraw &draw) noexcept {
  static_cast<void>(
      record_instance_list_clear(ctx.dev, sets.cull, draw.words, draw.views));
}

} // namespace

bool reveal_instance_sets(FrameFlushContext &ctx) noexcept {
  const InstanceSetResources *sets = revealing_sets(ctx);
  if (sets == nullptr) {
    return false;
  }
  InstanceSetStorage &storage = *sets->storage;
  const std::uint64_t frame = ctx.backend.view().renderedFrames;
  DepthPyramidView &pyramid = storage.pyramids[ctx.backend.currentView];
  InstanceOcclusion occlusion{};
  const bool built =
      build_depth_pyramid(ctx, sets->pyramid, pyramid) &&
      depth_pyramid_occlusion(pyramid, frame, *ctx.dev,
                              kInstanceSetOccludedView, &occlusion);
  const bool reveal =
      built && ctx.backend.cvars.instanceOcclusionReveal.get_bool(true);
  bool revealed = false;
  for (std::size_t i = 0U; storage.revealPending && (i < storage.viewCount);
       ++i) {
    InstanceCullDraw &draw = storage.revealDraws[i];
    if (draw.instanceCount == 0U) {
      continue;
    }
    if (reveal &&
        record_instance_reveal(ctx.dev, sets->cull, draw, occlusion)) {
      revealed = true;
      ++ctx.frameStats.instanceSetReveals;
    } else {
      drop_set_aside(ctx, *sets, draw);
      draw = InstanceCullDraw{};
    }
  }
  storage.revealPending = false;
  return revealed;
}

} // namespace engine::renderer
