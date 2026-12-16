// Implements the instance sets' shadow-view culls declared in
// instance_set_pass.h, apart from the pass's buffers and programs so the
// shadow flush links against the recording alone.

#include "instance_set_pass.h"

#include "command_buffer_context.h"
#include "command_buffer_flush_internal.h"

#include "engine/math/frustum.h"
#include "engine/renderer/command_buffer.h"

#include <cstddef>

namespace engine::renderer {

bool record_instance_set_shadow_view(FrameFlushContext &ctx,
                                     const InstanceSetResources &pass,
                                     std::uint32_t view,
                                     std::uint32_t lightLayers,
                                     const math::Frustum &frustum) noexcept {
  const InstanceSetList *list =
      (ctx.viewDesc != nullptr) ? ctx.viewDesc->instanceSets : nullptr;
  if (!pass.available || (pass.storage == nullptr) || (list == nullptr) ||
      (list->sets == nullptr) || (view == 0U) || (view >= kInstanceSetViews)) {
    return false;
  }
  InstanceSetStorage &storage = *pass.storage;
  std::array<bool, kMaxInstanceSets> &culled = storage.shadowCulled[view - 1U];
  for (std::size_t i = 0U; i < storage.viewCount; ++i) {
    InstanceCullDraw draw = storage.viewDraws[i];
    const InstanceSetDraw &set = list->sets[i];
    draw.view = view;
    culled[i] = (draw.instanceCount != 0U) && set.castShadows &&
                ((set.layers & lightLayers) != 0U) &&
                record_instance_cull(ctx.dev, pass.cull, draw, frustum);
  }
  return true;
}

bool instance_set_shadow_draw(const InstanceSetResources &pass,
                              std::uint32_t view, std::size_t i,
                              InstanceCullDraw *draw) noexcept {
  if ((pass.storage == nullptr) || (view == 0U) ||
      (view >= kInstanceSetViews) || (i >= pass.storage->viewCount) ||
      !pass.storage->shadowCulled[view - 1U][i]) {
    return false;
  }
  *draw = pass.storage->viewDraws[i];
  draw->view = view;
  return true;
}

} // namespace engine::renderer
