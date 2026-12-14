// Implements the bgfx backend's indirect draws: draw_indexed_indirect
// submits a run of the draws a dispatch wrote into an IndirectArgs storage
// buffer (a bgfx indirect buffer), each reading the geometry's whole index
// buffer over the run its arguments name.

#include "render_device_bgfx_context.h"

namespace engine::renderer::bgfx_backend {

namespace {

/// How many indices `record`'s index buffer holds; 0 when it has none or
/// it went stale.
std::int32_t index_count(const BgfxGeometryRecord &record) noexcept {
  const BgfxBufferRecord *index =
      device_context().buffers.resolve(record.indexBuffer);
  return ((index == nullptr) || !bgfx::isValid(index->index))
             ? 0
             : static_cast<std::int32_t>(index->sizeBytes /
                                         sizeof(std::uint32_t));
}

/// The arguments buffer behind `arguments` when it holds draws
/// [firstDraw, firstDraw + drawCount); nullptr otherwise.
const BgfxStorageBufferRecord *argument_run(DeviceStorageBufferHandle arguments,
                                            std::uint32_t firstDraw,
                                            std::uint32_t drawCount) noexcept {
  const BgfxStorageBufferRecord *buffer =
      device_context().storageBuffers.resolve(arguments.value);
  if ((buffer == nullptr) || (buffer->use != StorageBufferUse::IndirectArgs)) {
    return nullptr;
  }
  const std::uint32_t draws = buffer->elementCount / kIndirectDrawElements;
  return ((drawCount != 0U) && (firstDraw <= draws) &&
          (drawCount <= (draws - firstDraw)))
             ? buffer
             : nullptr;
}

void bgfx_draw_indexed_indirect(DeviceGeometryHandle geometry,
                                DeviceStorageBufferHandle arguments,
                                std::uint32_t firstDraw,
                                std::uint32_t drawCount) noexcept {
  BgfxDeviceContext &ctx = device_context();
  ++ctx.frameDraws;
  const BgfxGeometryRecord *record = ctx.geometries.resolve(geometry.value);
  const BgfxStorageBufferRecord *buffer =
      argument_run(arguments, firstDraw, drawCount);
  if (!device_has_draw_indirect() || (record == nullptr) ||
      (buffer == nullptr) || (record->indexBuffer == 0U)) {
    drop_operation("draw_indexed_indirect: no indirect draws, a stale or "
                   "index-less geometry, or draws outside an IndirectArgs "
                   "buffer");
    bgfx::discard();
    return;
  }
  // Each draw's arguments name its own run of the indices.
  if (!bgfx_apply_index_range(*record, 0, index_count(*record),
                              "draw_indexed_indirect: stale index buffer")) {
    bgfx::discard();
    return;
  }
  const BgfxProgramRecord *program =
      prepare_draw_submit(record->vertexInput, PrimitiveTopology::Triangles);
  if (program == nullptr) {
    bgfx::discard();
    return;
  }
  bgfx::submit(ctx.currentView, program->handle, buffer->indirect, firstDraw,
               drawCount);
}

} // namespace

bool device_has_draw_indirect() noexcept {
  constexpr std::uint64_t kNeeded = BGFX_CAPS_COMPUTE | BGFX_CAPS_DRAW_INDIRECT;
  return (bgfx::getCaps()->supported & kNeeded) == kNeeded;
}

void fill_bgfx_indirect_entries(RenderDevice *device) noexcept {
  device->caps.drawIndirect = device_has_draw_indirect();
  device->draw_indexed_indirect = &bgfx_draw_indexed_indirect;
}

} // namespace engine::renderer::bgfx_backend
