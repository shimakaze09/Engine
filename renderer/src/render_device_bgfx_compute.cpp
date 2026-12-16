// Implements the bgfx backend's compute entries: storage buffers (dynamic
// vertex buffers of vec4 floats, compute-readable, and compute-writable
// when the GPU writes them, or indirect buffers for draw arguments),
// the storage units that bind them and storage images to the next
// dispatch or draw, and dispatch itself, which records into compute
// passes -- views of their own, ordered after everything recorded before
// them. Compute programs link in render_device_bgfx_programs.cpp.

#include "render_device_bgfx_context.h"

#include "engine/core/logging.h"

#include <cstdio>
#include <cstring>

namespace engine::renderer::bgfx_backend {

namespace {

// 16M elements, 256 MiB: past any one simulation's state and inside
// bgfx's 32-bit memory sizes.
constexpr std::uint32_t kMaxStorageElements = 1U << 24U;
// Direct3D's cap on thread groups along one dimension of a dispatch, the
// smallest among the backends.
constexpr std::uint32_t kMaxDispatchGroups = 65535U;

bool device_has_compute() noexcept {
  return (bgfx::getCaps()->supported & BGFX_CAPS_COMPUTE) != 0U;
}

/// Destroys the bgfx buffer behind `record`, whichever kind it holds.
void destroy_bgfx_storage(const BgfxStorageBufferRecord &record) noexcept {
  if (bgfx::isValid(record.indirect)) {
    bgfx::destroy(record.indirect);
  } else {
    bgfx::destroy(record.handle);
  }
}

bgfx::Access::Enum bgfx_access(StorageAccess access) noexcept {
  switch (access) {
  case StorageAccess::Write:
    return bgfx::Access::Write;
  case StorageAccess::ReadWrite:
    return bgfx::Access::ReadWrite;
  case StorageAccess::Read:
  default:
    return bgfx::Access::Read;
  }
}

/// Clears every storage unit holding storage buffer `value`, so a
/// destroyed buffer is unbound rather than dropped at the next submit.
void unbind_storage_buffer_units(std::uint32_t value) noexcept {
  for (BgfxStorageBinding &binding : device_context().boundStorage) {
    if ((binding.kind == BgfxStorageKind::Buffer) && (binding.value == value)) {
      binding = BgfxStorageBinding{};
    }
  }
}

/// Whether `program` reads a sampler from `unit`.
bool program_samples_unit(const BgfxProgramRecord &program,
                          std::uint32_t unit) noexcept {
  const BgfxDeviceContext &ctx = device_context();
  for (std::uint16_t i = 0U; i < program.paramCount; ++i) {
    const BgfxGlobalUniform &param = ctx.uniforms[program.paramIndices[i]];
    if ((param.type == bgfx::UniformType::Sampler) &&
        (param.samplerStage == static_cast<std::int8_t>(unit))) {
      return true;
    }
  }
  return false;
}

/// Hands one storage unit's binding to bgfx for the next submit; false
/// when the bound resource has gone stale.
bool apply_storage_unit(std::uint8_t unit,
                        const BgfxStorageBinding &binding) noexcept {
  BgfxDeviceContext &ctx = device_context();
  if (binding.kind == BgfxStorageKind::Buffer) {
    const BgfxStorageBufferRecord *buffer =
        ctx.storageBuffers.resolve(binding.value);
    if (buffer == nullptr) {
      return false;
    }
    if (buffer->use == StorageBufferUse::IndirectArgs) {
      bgfx::setBuffer(unit, buffer->indirect, bgfx_access(binding.access));
    } else {
      bgfx::setBuffer(unit, buffer->handle, bgfx_access(binding.access));
    }
    return true;
  }
  const BgfxTextureRecord *texture = ctx.textures.resolve(binding.value);
  if (texture == nullptr) {
    return false;
  }
  bgfx::setImage(unit, texture->handle, binding.mip,
                 bgfx_access(binding.access));
  return true;
}

/// Creates the bgfx buffer behind a storage buffer: a CpuWritten one
/// filled from `initial` or zeroed (bgfx leaves new contents undefined),
/// a GpuWritten or GpuWords one left for its first dispatch to fill.
bgfx::DynamicVertexBufferHandle
create_bgfx_storage(std::uint32_t elementCount, StorageBufferUse use,
                    const float *initial) noexcept {
  bgfx::VertexLayout layout{};
  // A single-channel unsigned format, the one every backend takes atomics
  // on: HLSL has none on a four-channel typed buffer.
  if (use == StorageBufferUse::GpuWords) {
    layout.begin()
        .add(bgfx::Attrib::Position, 1, bgfx::AttribType::Float)
        .end();
    return bgfx::createDynamicVertexBuffer(elementCount * 4U, layout,
                                           BGFX_BUFFER_COMPUTE_READ_WRITE |
                                               BGFX_BUFFER_COMPUTE_FORMAT_32X1 |
                                               BGFX_BUFFER_COMPUTE_TYPE_UINT);
  }
  layout.begin().add(bgfx::Attrib::Position, 4, bgfx::AttribType::Float).end();
  constexpr std::uint16_t kFormat =
      BGFX_BUFFER_COMPUTE_FORMAT_32X4 | BGFX_BUFFER_COMPUTE_TYPE_FLOAT;
  if (use == StorageBufferUse::GpuWritten) {
    return bgfx::createDynamicVertexBuffer(
        elementCount, layout, BGFX_BUFFER_COMPUTE_READ_WRITE | kFormat);
  }
  // An instance stream advances by its vertex layout's stride, so an
  // Instances buffer's layout spans a whole instance; a dispatch still
  // reads it element by element through the compute format.
  if (use == StorageBufferUse::Instances) {
    layout.begin()
        .add(bgfx::Attrib::TexCoord7, 4, bgfx::AttribType::Float)
        .add(bgfx::Attrib::TexCoord6, 4, bgfx::AttribType::Float)
        .add(bgfx::Attrib::TexCoord5, 4, bgfx::AttribType::Float)
        .add(bgfx::Attrib::TexCoord4, 4, bgfx::AttribType::Float)
        .add(bgfx::Attrib::TexCoord3, 4, bgfx::AttribType::Float)
        .end();
  }
  const std::uint32_t bytes = elementCount * kStorageElementBytes;
  const bgfx::Memory *contents = nullptr;
  if (initial != nullptr) {
    contents = bgfx::copy(initial, bytes);
  } else {
    contents = bgfx::alloc(bytes);
    std::memset(contents->data, 0, bytes);
  }
  return bgfx::createDynamicVertexBuffer(contents, layout,
                                         BGFX_BUFFER_COMPUTE_READ | kFormat);
}

/// Why a storage buffer of `elementCount` elements written as `use`, from
/// `initial`, cannot be made; nullptr when it can.
const char *storage_refusal(std::uint32_t elementCount, StorageBufferUse use,
                            const float *initial) noexcept {
  if (!device_has_compute()) {
    return "create_storage_buffer: no compute on this device";
  }
  const bool cpuWritten = (use == StorageBufferUse::CpuWritten) ||
                          (use == StorageBufferUse::Instances);
  if ((elementCount == 0U) || (elementCount > kMaxStorageElements) ||
      (!cpuWritten && (initial != nullptr))) {
    return "create_storage_buffer: element count out of range, or initial "
           "data for a buffer the GPU writes";
  }
  if ((use == StorageBufferUse::IndirectArgs) &&
      (!device_has_draw_indirect() ||
       ((elementCount % kIndirectDrawElements) != 0U))) {
    return "create_storage_buffer: no indirect draws on this device, or "
           "draw arguments that are not whole draws";
  }
  if ((use == StorageBufferUse::Instances) &&
      (!device_has_draw_indirect() ||
       ((elementCount % kInstanceElements) != 0U))) {
    return "create_storage_buffer: no indirect draws on this device, or "
           "instances that are not whole";
  }
  return nullptr;
}

DeviceStorageBufferHandle
bgfx_create_storage_buffer(std::uint32_t elementCount, StorageBufferUse use,
                           const float *initial) noexcept {
  if (const char *why = storage_refusal(elementCount, use, initial);
      why != nullptr) {
    drop_operation(why);
    return kInvalidDeviceStorageBuffer;
  }
  BgfxStorageBufferRecord record{};
  record.elementCount = elementCount;
  record.use = use;
  if (use == StorageBufferUse::IndirectArgs) {
    record.indirect =
        bgfx::createIndirectBuffer(elementCount / kIndirectDrawElements);
  } else {
    record.handle = create_bgfx_storage(elementCount, use, initial);
  }
  if (!bgfx::isValid(record.handle) && !bgfx::isValid(record.indirect)) {
    core::log_message(core::LogLevel::Error, "render_device",
                      "bgfx backend: storage buffer creation failed");
    return kInvalidDeviceStorageBuffer;
  }
  BgfxDeviceContext &ctx = device_context();
  const std::uint32_t value = ctx.storageBuffers.allocate(record);
  if (value == 0U) {
    destroy_bgfx_storage(record);
    drop_operation("create_storage_buffer: table full");
    return kInvalidDeviceStorageBuffer;
  }
  ++ctx.stats.liveBuffers;
  ctx.stats.bufferBytes +=
      static_cast<std::uint64_t>(elementCount) * kStorageElementBytes;
  return DeviceStorageBufferHandle{value};
}

void bgfx_update_storage_buffer(DeviceStorageBufferHandle buffer,
                                std::uint32_t firstElement, const float *data,
                                std::uint32_t elementCount) noexcept {
  const BgfxStorageBufferRecord *record =
      device_context().storageBuffers.resolve(buffer.value);
  if (record == nullptr) {
    drop_operation("update_storage_buffer: stale buffer");
    return;
  }
  const bool instances = record->use == StorageBufferUse::Instances;
  if ((record->use != StorageBufferUse::CpuWritten) && !instances) {
    drop_operation("update_storage_buffer: the GPU writes this buffer");
    return;
  }
  // bgfx counts the start in the buffer's vertices: whole instances for
  // an Instances buffer.
  const std::uint32_t perVertex = instances ? kInstanceElements : 1U;
  if ((data == nullptr) || (elementCount == 0U) ||
      (firstElement > record->elementCount) ||
      (elementCount > (record->elementCount - firstElement)) ||
      ((firstElement % perVertex) != 0U) ||
      ((elementCount % perVertex) != 0U)) {
    drop_operation("update_storage_buffer: range outside the buffer or "
                   "splitting an instance");
    return;
  }
  bgfx::update(record->handle, firstElement / perVertex,
               bgfx::copy(data, elementCount * kStorageElementBytes));
}

void bgfx_destroy_storage_buffer(DeviceStorageBufferHandle buffer) noexcept {
  BgfxDeviceContext &ctx = device_context();
  const BgfxStorageBufferRecord *record =
      ctx.storageBuffers.resolve(buffer.value);
  if (record == nullptr) {
    return; // idempotent destroy
  }
  destroy_bgfx_storage(*record);
  --ctx.stats.liveBuffers;
  ctx.stats.bufferBytes -=
      static_cast<std::uint64_t>(record->elementCount) * kStorageElementBytes;
  ctx.storageBuffers.release(buffer.value);
  unbind_storage_buffer_units(buffer.value);
}

void bgfx_bind_storage_buffer(std::uint32_t unit,
                              DeviceStorageBufferHandle buffer,
                              StorageAccess access) noexcept {
  BgfxDeviceContext &ctx = device_context();
  if (unit >= kMaxTextureSlots) {
    drop_operation("bind_storage_buffer: unit out of range");
    return;
  }
  BgfxStorageBinding &binding = ctx.boundStorage[unit];
  if (buffer.value == 0U) {
    binding = BgfxStorageBinding{};
    return;
  }
  const BgfxStorageBufferRecord *record =
      ctx.storageBuffers.resolve(buffer.value);
  if (record == nullptr) {
    drop_operation("bind_storage_buffer: stale buffer");
    return;
  }
  if (((record->use == StorageBufferUse::CpuWritten) ||
       (record->use == StorageBufferUse::Instances)) &&
      (access != StorageAccess::Read)) {
    drop_operation("bind_storage_buffer: write access to a CPU-written "
                   "buffer");
    return;
  }
  binding.kind = BgfxStorageKind::Buffer;
  binding.value = buffer.value;
  binding.mip = 0U;
  binding.access = access;
}

void bgfx_bind_storage_image(std::uint32_t unit, DeviceTextureHandle texture,
                             std::int32_t mip, StorageAccess access) noexcept {
  BgfxDeviceContext &ctx = device_context();
  if (unit >= kMaxTextureSlots) {
    drop_operation("bind_storage_image: unit out of range");
    return;
  }
  BgfxStorageBinding &binding = ctx.boundStorage[unit];
  if (texture.value == 0U) {
    binding = BgfxStorageBinding{};
    return;
  }
  const BgfxTextureRecord *record = ctx.textures.resolve(texture.value);
  if ((record == nullptr) || !record->storage || (mip < 0) ||
      (mip >= record->mipLevels)) {
    drop_operation("bind_storage_image: stale texture, not a storage "
                   "texture, or a mip it does not have");
    return;
  }
  binding.kind = BgfxStorageKind::Image;
  binding.value = texture.value;
  binding.mip = static_cast<std::uint8_t>(mip);
  binding.access = access;
}

void bgfx_dispatch(std::uint32_t groupsX, std::uint32_t groupsY,
                   std::uint32_t groupsZ) noexcept {
  BgfxDeviceContext &ctx = device_context();
  BgfxProgramRecord *program = current_program_record();
  if ((program == nullptr) || !program->compute) {
    drop_operation("dispatch: no compute program bound");
    return;
  }
  if ((groupsX > kMaxDispatchGroups) || (groupsY > kMaxDispatchGroups) ||
      (groupsZ > kMaxDispatchGroups)) {
    drop_operation("dispatch: group count past the device limit");
    return;
  }
  // Zero groups is no work, not a fault: a simulation with nothing alive
  // dispatches nothing.
  if ((groupsX == 0U) || (groupsY == 0U) || (groupsZ == 0U)) {
    return;
  }
  if (!ctx.computePass) {
    std::uint16_t view = 0U;
    if (!claim_sequential_view(BGFX_INVALID_HANDLE, &view)) {
      return;
    }
    ctx.currentView = view;
    ctx.computePass = true;
  }
  if (!apply_storage_bindings(*program)) {
    bgfx::discard();
    return;
  }
  apply_staged_uniforms();
  apply_program_samplers(*program);
  bgfx::dispatch(ctx.currentView, program->handle, groupsX, groupsY, groupsZ);
}

} // namespace

bool view_accepts_draws(const char *what) noexcept {
  if (!device_context().computePass) {
    return true;
  }
  char message[96] = {};
  std::snprintf(message, sizeof(message),
                "%s: in a compute pass (bind a render target)", what);
  drop_operation(message);
  return false;
}

BgfxProgramRecord *draw_program_record() noexcept {
  if (!view_accepts_draws("draw")) {
    return nullptr;
  }
  BgfxProgramRecord *program = current_program_record();
  if (program == nullptr) {
    drop_operation("draw: no program bound (cooked programs only)");
    return nullptr;
  }
  if (program->compute) {
    drop_operation("draw: a compute program is bound");
    return nullptr;
  }
  return program;
}

bool apply_storage_bindings(const BgfxProgramRecord &program) noexcept {
  const BgfxDeviceContext &ctx = device_context();
  for (std::uint8_t unit = 0U; unit < kMaxTextureSlots; ++unit) {
    const BgfxStorageBinding &binding = ctx.boundStorage[unit];
    if (binding.kind == BgfxStorageKind::None) {
      continue;
    }
    if (program_samples_unit(program, unit)) {
      drop_operation("submit: a storage unit is also one of the program's "
                     "sampler units");
      return false;
    }
    if (!apply_storage_unit(unit, binding)) {
      drop_operation("submit: a storage unit holds a stale resource");
      return false;
    }
  }
  return true;
}

void leave_compute_pass() noexcept {
  BgfxDeviceContext &ctx = device_context();
  ctx.computePass = false;
  for (BgfxStorageBinding &binding : ctx.boundStorage) {
    binding = BgfxStorageBinding{};
  }
}

bool storage_texture_allowed(const TextureDesc &desc,
                             bgfx::TextureFormat::Enum format) noexcept {
  if (!device_has_compute()) {
    drop_operation("create_texture: storage textures need caps.compute");
    return false;
  }
  if ((desc.kind != TextureKind::Tex2D) || (desc.pixels != nullptr) ||
      desc.cpuUpdatable || desc.srgb) {
    drop_operation("create_texture: a storage texture is an empty, linear "
                   "Tex2D");
    return false;
  }
  if ((bgfx::getCaps()->formats[format] &
       BGFX_CAPS_FORMAT_TEXTURE_IMAGE_WRITE) == 0U) {
    drop_operation("create_texture: the device cannot write this format "
                   "from a shader");
    return false;
  }
  return true;
}

void release_storage_buffers() noexcept {
  BgfxDeviceContext &ctx = device_context();
  if (ctx.mode == BgfxBackendMode::Bgfx) {
    ctx.storageBuffers.for_each_live(
        [](BgfxStorageBufferRecord &record) noexcept {
          destroy_bgfx_storage(record);
        });
  }
  ctx.storageBuffers.clear();
  leave_compute_pass();
}

void fill_bgfx_compute_entries(RenderDevice *device) noexcept {
  device->caps.compute = device_has_compute();
  device->create_compute_program_binary = &bgfx_create_compute_program_binary;
  device->create_storage_buffer = &bgfx_create_storage_buffer;
  device->update_storage_buffer = &bgfx_update_storage_buffer;
  device->destroy_storage_buffer = &bgfx_destroy_storage_buffer;
  device->bind_storage_buffer = &bgfx_bind_storage_buffer;
  device->bind_storage_image = &bgfx_bind_storage_image;
  device->dispatch = &bgfx_dispatch;
}

} // namespace engine::renderer::bgfx_backend
