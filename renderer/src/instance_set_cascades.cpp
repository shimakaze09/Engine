// Implements the instance sets' directional cascade culls declared in
// instance_set_pass.h, apart from the pass's buffers and programs so the
// shadow flush links against the recording alone.

#include "instance_set_pass.h"

#include "command_buffer_context.h"
#include "command_buffer_flush_internal.h"

#include "engine/math/frustum.h"
#include "engine/renderer/command_buffer.h"

#include <cstddef>

namespace engine::renderer {

bool record_instance_set_cascades(
    FrameFlushContext &ctx, const InstanceSetResources &pass,
    std::uint32_t lightLayers,
    const std::array<math::Mat4, kShadowCascadeCount>
        &lightViewProjections) noexcept {
  const InstanceSetList *list =
      (ctx.viewDesc != nullptr) ? ctx.viewDesc->instanceSets : nullptr;
  if (!pass.available || (pass.storage == nullptr) || (list == nullptr) ||
      (list->sets == nullptr)) {
    return false;
  }
  InstanceSetStorage &storage = *pass.storage;
  for (std::size_t c = 0U; c < kShadowCascadeCount; ++c) {
    const math::Frustum frustum =
        cascade_caster_frustum(lightViewProjections[c]);
    for (std::size_t i = 0U; i < storage.viewCount; ++i) {
      InstanceCullDraw draw = storage.viewDraws[i];
      storage.cascadeDraws[c][i] = InstanceCullDraw{};
      const InstanceSetDraw &set = list->sets[i];
      if ((draw.instanceCount == 0U) || !set.castShadows ||
          ((set.layers & lightLayers) == 0U)) {
        continue;
      }
      draw.firstDraw =
          instance_set_first_draw(1U + static_cast<std::uint32_t>(c),
                                  storage.slots[storage.viewSlots[i]].capacity);
      if (record_instance_cull(ctx.dev, pass.cull, draw, frustum)) {
        storage.cascadeDraws[c][i] = draw;
      }
    }
  }
  return true;
}

} // namespace engine::renderer
