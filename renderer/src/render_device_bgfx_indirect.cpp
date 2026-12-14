// Implements the bgfx backend's indirect draws: draw_indexed_indirect
// submits a run of the draws a dispatch wrote into an IndirectArgs storage
// buffer (a bgfx indirect buffer), each reading the geometry's whole index
// buffer over the run its arguments name, and draw_instances_indirect
// submits them with an Instances storage buffer as their instance data.

#include "render_device_bgfx_context.h"

#include "engine/renderer/pipeline_key.h"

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

/// The Instances buffer behind `instances`; nullptr for another use or a
/// stale handle.
const BgfxStorageBufferRecord *
instance_buffer(DeviceStorageBufferHandle instances) noexcept {
  const BgfxStorageBufferRecord *buffer =
      device_context().storageBuffers.resolve(instances.value);
  return ((buffer != nullptr) && (buffer->use == StorageBufferUse::Instances))
             ? buffer
             : nullptr;
}

/// The layout an Instances buffer is read through: kInstanceElements
/// vec4s, the model's columns then the parameters.
VertexLayout instance_layout() noexcept {
  VertexLayout layout{};
  layout.strideBytes =
      static_cast<std::int32_t>(kInstanceElements * kStorageElementBytes);
  for (std::uint32_t i = 0U; i < kInstanceElements; ++i) {
    layout.attributes[i] = {
        static_cast<VertexSemantic>(
            static_cast<std::uint8_t>(VertexSemantic::InstanceModel0) + i),
        4, static_cast<std::int32_t>(i * kStorageElementBytes)};
  }
  layout.attributeCount = kInstanceElements;
  return layout;
}

/// Submits draws [firstDraw, firstDraw + drawCount) of `arguments` over
/// `geometry`, with `instances` as their instance data when it is set:
/// the two entries' shared body.
void submit_indirect(DeviceGeometryHandle geometry,
                     DeviceStorageBufferHandle instances,
                     DeviceStorageBufferHandle arguments,
                     std::uint32_t firstDraw, std::uint32_t drawCount,
                     const char *refusal) noexcept {
  BgfxDeviceContext &ctx = device_context();
  ++ctx.frameDraws;
  const BgfxGeometryRecord *record = ctx.geometries.resolve(geometry.value);
  const BgfxStorageBufferRecord *buffer =
      argument_run(arguments, firstDraw, drawCount);
  const bool instanced = instances.value != 0U;
  const BgfxStorageBufferRecord *stream =
      instanced ? instance_buffer(instances) : nullptr;
  if (!device_has_draw_indirect() || (record == nullptr) ||
      (buffer == nullptr) || (record->indexBuffer == 0U) ||
      (instanced && (stream == nullptr))) {
    drop_operation(refusal);
    bgfx::discard();
    return;
  }
  // Each draw's arguments name its own run of the indices.
  if (!bgfx_apply_index_range(*record, 0, index_count(*record),
                              "indirect draw: stale index buffer")) {
    bgfx::discard();
    return;
  }
  const std::uint64_t input =
      instanced ? instanced_input_hash(record->vertexInput, instance_layout())
                : record->vertexInput;
  const BgfxProgramRecord *program =
      prepare_draw_submit(input, PrimitiveTopology::Triangles);
  if (program == nullptr) {
    bgfx::discard();
    return;
  }
  if (instanced) {
    bgfx::setInstanceDataBuffer(stream->handle, 0U,
                                stream->elementCount / kInstanceElements);
  }
  bgfx::submit(ctx.currentView, program->handle, buffer->indirect, firstDraw,
               drawCount);
}

void bgfx_draw_indexed_indirect(DeviceGeometryHandle geometry,
                                DeviceStorageBufferHandle arguments,
                                std::uint32_t firstDraw,
                                std::uint32_t drawCount) noexcept {
  submit_indirect(geometry, kInvalidDeviceStorageBuffer, arguments, firstDraw,
                  drawCount,
                  "draw_indexed_indirect: no indirect draws, a stale or "
                  "index-less geometry, or draws outside an IndirectArgs "
                  "buffer");
}

void bgfx_draw_instances_indirect(DeviceGeometryHandle geometry,
                                  DeviceStorageBufferHandle instances,
                                  DeviceStorageBufferHandle arguments,
                                  std::uint32_t firstDraw,
                                  std::uint32_t drawCount) noexcept {
  submit_indirect(geometry, instances, arguments, firstDraw, drawCount,
                  "draw_instances_indirect: no indirect draws, a stale or "
                  "index-less geometry, draws outside an IndirectArgs "
                  "buffer, or instances that are not an Instances buffer");
}

} // namespace

bool device_has_draw_indirect() noexcept {
  constexpr std::uint64_t kNeeded = BGFX_CAPS_COMPUTE | BGFX_CAPS_DRAW_INDIRECT;
  return (bgfx::getCaps()->supported & kNeeded) == kNeeded;
}

void fill_bgfx_indirect_entries(RenderDevice *device) noexcept {
  device->caps.drawIndirect = device_has_draw_indirect();
  device->draw_indexed_indirect = &bgfx_draw_indexed_indirect;
  device->draw_instances_indirect = &bgfx_draw_instances_indirect;
}

} // namespace engine::renderer::bgfx_backend
