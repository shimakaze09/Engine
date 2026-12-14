// Implements the bgfx backend's buffer entries: index data realized at
// once as resizable 32-bit dynamic index buffers, vertex data staged on
// the CPU until a geometry or instance stream gives it the layout bgfx
// wants at creation, stream data handed to bgfx per draw, and the
// device's account of the GPU bytes its buffers hold, storage buffers'
// included (render_device_bgfx_compute.cpp counts those).

#include "render_device_bgfx_context.h"

#include "engine/core/logging.h"

#include <algorithm>
#include <cstdint>
#include <cstdlib>
#include <cstring>

namespace engine::renderer::bgfx_backend {

using bgfx_detail::bgfx_stride_layout;
using bgfx_detail::bgfx_vertex_layout;

namespace {

/// The bytes a 32-bit index buffer of `sizeBytes` holds: bgfx sizes it in
/// whole indices, one at least.
std::uint64_t index_storage_bytes(std::uint32_t sizeBytes) noexcept {
  return 4ULL * ((sizeBytes > 4U) ? (sizeBytes / 4U) : 1U);
}

// CPU copies of vertex buffers not yet realized on the GPU (see
// BgfxBufferRecord::staging), counted on the device context so a leak is
// observable: shutdown has to free every one still held by a live record.
void *staging_alloc(std::size_t bytes) noexcept {
  void *block = std::malloc(bytes);
  if (block != nullptr) {
    ++device_context().liveStagingBlocks;
  }
  return block;
}

void staging_free(void *block) noexcept {
  if (block != nullptr) {
    std::free(block);
    --device_context().liveStagingBlocks;
  }
}

/// Makes `record`'s index storage, uploading `data` when given; false,
/// logged, when bgfx refuses it. Compute-readable, which gives the buffer
/// storage of its own: bgfx otherwise suballocates a dynamic index buffer
/// from a shared one and binds that whole buffer for an indirect draw,
/// whose first index would then not be the geometry's.
bool create_index_storage(BgfxBufferRecord &record, const void *data,
                          std::uint32_t sizeBytes) noexcept {
  record.index = bgfx::createDynamicIndexBuffer(
      (sizeBytes > 4U) ? (sizeBytes / 4U) : 1U,
      BGFX_BUFFER_INDEX32 | BGFX_BUFFER_ALLOW_RESIZE |
          BGFX_BUFFER_COMPUTE_READ);
  if (!bgfx::isValid(record.index)) {
    core::log_message(core::LogLevel::Error, "render_device",
                      "bgfx backend: index buffer creation failed");
    return false;
  }
  if ((data != nullptr) && (sizeBytes > 0U)) {
    bgfx::update(record.index, 0U, bgfx::copy(data, sizeBytes));
  }
  record.gpuBytes = index_storage_bytes(sizeBytes);
  return true;
}

/// Copies `data` into a staging block for `record`; false, logged, when
/// the block cannot be allocated.
bool stage_vertex_data(BgfxBufferRecord &record, const void *data,
                       std::uint32_t sizeBytes) noexcept {
  record.staging = staging_alloc(sizeBytes);
  if (record.staging == nullptr) {
    core::log_message(core::LogLevel::Error, "render_device",
                      "bgfx backend: vertex staging allocation failed");
    return false;
  }
  record.stagingBytes = sizeBytes;
  std::memcpy(record.staging, data, sizeBytes);
  return true;
}

/// Records that `record`'s GPU storage now takes `bytes`.
void account_gpu_bytes(BgfxBufferRecord &record, std::uint64_t bytes) noexcept {
  DeviceDebugStats &stats = device_context().stats;
  stats.bufferBytes = stats.bufferBytes - record.gpuBytes + bytes;
  record.gpuBytes = bytes;
}

/// Writes `bytes` of `data` into an unrealized vertex buffer's staging
/// copy, which always holds the buffer's whole size, because realization
/// (and a stream draw) reads sizeBytes from it: an update smaller than the
/// buffer, or one into a buffer created without data, must not leave a
/// block sized to the update behind. Growth keeps the bytes already
/// written. False, with the drop counted, when the block cannot grow.
bool write_staging(BgfxBufferRecord &record, const void *data,
                   std::uint32_t bytes, bool allowGrow) noexcept {
  const std::uint32_t required =
      (allowGrow && (bytes > static_cast<std::uint32_t>(record.sizeBytes)))
          ? bytes
          : static_cast<std::uint32_t>(record.sizeBytes);
  if ((record.staging == nullptr) || (record.stagingBytes < required)) {
    void *grown = staging_alloc(required);
    if (grown == nullptr) {
      drop_operation("update_buffer: staging allocation failed");
      return false;
    }
    std::memset(grown, 0, required);
    if (record.staging != nullptr) {
      std::memcpy(grown, record.staging, record.stagingBytes);
    }
    staging_free(record.staging);
    record.staging = grown;
    record.stagingBytes = required;
  }
  std::memcpy(record.staging, data, bytes);
  return true;
}

DeviceBufferHandle bgfx_create_buffer(const BufferDesc &desc) noexcept {
  if (desc.sizeBytes < 0) {
    drop_operation("create_buffer: negative size");
    return kInvalidDeviceBuffer;
  }
  if (desc.usage == BufferUsage::Uniform) {
    // bgfx exposes no arbitrary uniform-buffer binding; the caps flag is
    // false and callers gate on it (uniform data reaches shaders through
    // named parameters instead).
    BgfxDeviceContext &ctx = device_context();
    if (!ctx.uniformBuffersLogged) {
      ctx.uniformBuffersLogged = true;
      core::log_message(core::LogLevel::Info, "render_device",
                        "bgfx backend: uniform buffers unavailable "
                        "(caps.uniformBlocks false)");
    }
    return kInvalidDeviceBuffer;
  }
  BgfxBufferRecord record{};
  record.usage = desc.usage;
  record.access = desc.access;
  record.sizeBytes = static_cast<std::int32_t>(desc.sizeBytes);
  const auto sizeBytes = static_cast<std::uint32_t>(desc.sizeBytes);
  // Both access modes realize as resizable dynamic storage: the engine
  // contract lets "static" buffers be re-specified, which bgfx static
  // buffers cannot do. Vertex data stages CPU-side until a geometry or
  // instance-stream attachment supplies the layout bgfx requires at
  // buffer creation.
  const bool made = (desc.usage == BufferUsage::Index)
                        ? create_index_storage(record, desc.data, sizeBytes)
                        : ((desc.data == nullptr) || (sizeBytes == 0U) ||
                           stage_vertex_data(record, desc.data, sizeBytes));
  if (!made) {
    return kInvalidDeviceBuffer;
  }
  BgfxDeviceContext &ctx = device_context();
  const std::uint32_t value = ctx.buffers.allocate(record);
  if (value == 0U) {
    if (bgfx::isValid(record.index)) {
      bgfx::destroy(record.index);
    }
    staging_free(record.staging);
    drop_operation("create_buffer: table full");
    return kInvalidDeviceBuffer;
  }
  ++ctx.stats.liveBuffers;
  ctx.stats.bufferBytes += record.gpuBytes;
  return DeviceBufferHandle{value};
}

/// Shared upload for update_buffer / update_buffer_range; allowGrow
/// distinguishes full re-specification from prefix overwrite. A grown
/// dynamic buffer is resized by bgfx to the update and counted so.
void bgfx_buffer_upload(DeviceBufferHandle buffer, const void *data,
                        std::ptrdiff_t sizeBytes, bool allowGrow) noexcept {
  BgfxBufferRecord *record = device_context().buffers.resolve(buffer.value);
  if ((record == nullptr) || (data == nullptr) || (sizeBytes <= 0)) {
    drop_operation("update_buffer: stale handle or invalid data");
    return;
  }
  if (!allowGrow &&
      (sizeBytes > static_cast<std::ptrdiff_t>(record->sizeBytes))) {
    drop_operation("update_buffer_range: exceeds allocated size");
    return;
  }
  const auto bytes = static_cast<std::uint32_t>(sizeBytes);
  if (bgfx::isValid(record->index)) {
    bgfx::update(record->index, 0U, bgfx::copy(data, bytes));
    account_gpu_bytes(*record,
                      std::max(record->gpuBytes, index_storage_bytes(bytes)));
  } else if (bgfx::isValid(record->vertex)) {
    bgfx::update(record->vertex, 0U, bgfx::copy(data, bytes));
    account_gpu_bytes(*record,
                      std::max<std::uint64_t>(record->gpuBytes, bytes));
  } else if ((record->usage == BufferUsage::Vertex) &&
             !write_staging(*record, data, bytes, allowGrow)) {
    return;
  }
  if (allowGrow &&
      (sizeBytes > static_cast<std::ptrdiff_t>(record->sizeBytes))) {
    record->sizeBytes = static_cast<std::int32_t>(sizeBytes);
  }
}

void bgfx_update_buffer(DeviceBufferHandle buffer, const void *data,
                        std::ptrdiff_t sizeBytes) noexcept {
  bgfx_buffer_upload(buffer, data, sizeBytes, true);
}

void bgfx_update_buffer_range(DeviceBufferHandle buffer, const void *data,
                              std::ptrdiff_t sizeBytes) noexcept {
  bgfx_buffer_upload(buffer, data, sizeBytes, false);
}

void bgfx_destroy_buffer(DeviceBufferHandle buffer) noexcept {
  if (buffer.value == 0U) {
    return;
  }
  BgfxDeviceContext &ctx = device_context();
  BgfxBufferRecord *record = ctx.buffers.resolve(buffer.value);
  if (record == nullptr) {
    return; // idempotent destroy
  }
  if (bgfx::isValid(record->vertex)) {
    bgfx::destroy(record->vertex);
  }
  if (bgfx::isValid(record->index)) {
    bgfx::destroy(record->index);
  }
  staging_free(record->staging);
  record->staging = nullptr;
  --ctx.stats.liveBuffers;
  ctx.stats.bufferBytes -= record->gpuBytes;
  ctx.buffers.release(buffer.value);
}

void bgfx_bind_uniform_buffer_slot(std::uint32_t,
                                   DeviceBufferHandle buffer) noexcept {
  if (buffer.value == 0U) {
    return;
  }
  drop_operation("bind_uniform_buffer_slot: caps.uniformBlocks is false");
}

} // namespace

bool bgfx_realize_vertex_buffer(BgfxBufferRecord *record,
                                std::int32_t strideBytes,
                                const VertexLayout *engineLayout) noexcept {
  if (bgfx::isValid(record->vertex) || record->streamLayoutValid) {
    return record->strideBytes == strideBytes;
  }
  if (strideBytes <= 0) {
    return false;
  }
  bgfx::VertexLayout strideLayout{};
  if (engineLayout != nullptr) {
    if (!bgfx_vertex_layout(*engineLayout, &strideLayout)) {
      return false;
    }
  } else {
    bgfx_stride_layout(strideBytes, &strideLayout);
  }
  if (record->access == BufferAccess::Stream) {
    // Stream data stays CPU-side and is re-supplied as transient data on
    // every draw; only the layout and stride are fixed here.
    record->streamLayout = strideLayout;
    record->streamLayoutValid = true;
    record->strideBytes = strideBytes;
    return true;
  }
  const auto count = static_cast<std::uint32_t>(
      (record->sizeBytes > strideBytes) ? (record->sizeBytes / strideBytes)
                                        : 1);
  record->vertex = bgfx::createDynamicVertexBuffer(count, strideLayout,
                                                   BGFX_BUFFER_ALLOW_RESIZE);
  if (!bgfx::isValid(record->vertex)) {
    return false;
  }
  record->strideBytes = strideBytes;
  account_gpu_bytes(*record, static_cast<std::uint64_t>(count) *
                                 static_cast<std::uint64_t>(strideBytes));
  if (record->staging != nullptr) {
    bgfx::update(record->vertex, 0U,
                 bgfx::copy(record->staging,
                            static_cast<std::uint32_t>(record->sizeBytes)));
    staging_free(record->staging);
    record->staging = nullptr;
    record->stagingBytes = 0U;
  }
  return true;
}

void release_buffer_staging() noexcept {
  device_context().buffers.for_each_live([](BgfxBufferRecord &record) noexcept {
    staging_free(record.staging);
    record.staging = nullptr;
  });
}

void fill_bgfx_buffer_entries(RenderDevice *device) noexcept {
  device->create_buffer = &bgfx_create_buffer;
  device->update_buffer = &bgfx_update_buffer;
  device->update_buffer_range = &bgfx_update_buffer_range;
  device->destroy_buffer = &bgfx_destroy_buffer;
  device->bind_uniform_buffer_slot = &bgfx_bind_uniform_buffer_slot;
}

} // namespace engine::renderer::bgfx_backend
