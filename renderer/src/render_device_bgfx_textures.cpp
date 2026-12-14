// Implements the bgfx backend's texture entries: staging client texels
// into the layout bgfx takes (half packing, RGBA widening, a generated mip
// chain), validating a texture descriptor against the engine contract and
// the device, and creating, updating, destroying and binding textures in
// the device's generational table. Render targets attach these textures
// in render_device_bgfx_targets.cpp.

#include "render_device_bgfx_context.h"

#include "engine/core/logging.h"
#include "texel_downsample.h"

#if defined(__GNUC__) || defined(__clang__)
#pragma GCC diagnostic push
#pragma GCC diagnostic ignored "-Wpedantic"
#pragma GCC diagnostic ignored "-Wunused-parameter"
#pragma GCC diagnostic ignored "-Wshadow"
#endif
#if defined(_MSC_VER)
#pragma warning(push, 3)
#endif
#include <bx/math.h>
#if defined(_MSC_VER)
#pragma warning(pop)
#endif
#if defined(__GNUC__) || defined(__clang__)
#pragma GCC diagnostic pop
#endif

#include <algorithm>
#include <cstdint>
#include <cstring>
#include <memory>
#include <new>

namespace engine::renderer::bgfx_backend {

using bgfx_detail::bgfx_sampler_flags;
using bgfx_detail::bgfx_texel_upload;
using bgfx_detail::BgfxTexelUpload;
using bgfx_detail::TexelStagingOp;

namespace {

// --- Texel staging ---

/// Row stride handed to bgfx for staged texels. stage_texels packs rows
/// tightly, and this sentinel tells every backend to derive the stride
/// from the rect's own width in 32-bit arithmetic. A stride computed here
/// would be a 16-bit value that cannot represent a 65536-byte row (RGBA8
/// at 16384 or RGBA16F at 8192 wide): it wraps to zero and the backend
/// reads every row from the same offset.
constexpr std::uint16_t kTightlyPackedPitch = UINT16_MAX;

/// Writes one rectangle of client texels to `dst` in the bgfx layout,
/// applying the format's staging operation (half packing / RGBA
/// widening). `dst` holds width * height * dstBytesPerPixel bytes.
void stage_texels_into(const BgfxTexelUpload &shape, std::int32_t width,
                       std::int32_t height, const void *pixels,
                       std::uint8_t *dst) noexcept {
  const std::uint64_t pixelCount =
      static_cast<std::uint64_t>(width) * static_cast<std::uint64_t>(height);
  if (shape.op == TexelStagingOp::Copy) {
    std::memcpy(
        dst, pixels,
        static_cast<std::size_t>(
            pixelCount * static_cast<std::uint64_t>(shape.dstBytesPerPixel)));
    return;
  }
  const float *src = static_cast<const float *>(pixels);
  std::uint16_t *out = reinterpret_cast<std::uint16_t *>(dst);
  constexpr std::uint16_t kOneHalf = 0x3C00U;
  for (std::uint64_t i = 0U; i < pixelCount; ++i) {
    for (std::int32_t c = 0; c < shape.components; ++c) {
      *out++ = bx::halfFromFloat(*src++);
    }
    if (shape.op == TexelStagingOp::WidenPackHalf) {
      *out++ = kOneHalf;
    }
  }
}

/// Stages one rectangle of client texels into bgfx-owned memory. Returns
/// nullptr when the size overflows bgfx's 32-bit allocation limit.
const bgfx::Memory *stage_texels(const BgfxTexelUpload &shape,
                                 std::int32_t width, std::int32_t height,
                                 const void *pixels) noexcept {
  const std::uint64_t dstBytes =
      static_cast<std::uint64_t>(width) * static_cast<std::uint64_t>(height) *
      static_cast<std::uint64_t>(shape.dstBytesPerPixel);
  if ((dstBytes == 0U) || (dstBytes > 0x7FFFFFFFU)) {
    return nullptr;
  }
  const bgfx::Memory *mem = bgfx::alloc(static_cast<std::uint32_t>(dstBytes));
  stage_texels_into(shape, width, height, pixels, mem->data);
  return mem;
}

/// A texture's contents to stage: its client texels per face (one for a
/// 2D texture, six for a cube; a null face stays zero), their encoding,
/// and the level-0 extent and level count of the chain to build.
struct TexelChain final {
  BgfxTexelUpload shape{};
  TexelData data = TexelData::U8;
  bool srgb = false;
  std::int32_t width = 0;
  std::int32_t height = 0;
  std::int32_t levels = 1;
  const void *const *facePixels = nullptr;
  std::int32_t faceCount = 1;
};

/// Bytes one face's whole chain takes in the bgfx layout.
std::uint64_t chain_face_bytes(const TexelChain &chain) noexcept {
  std::uint64_t bytes = 0U;
  for (std::int32_t level = 0; level < chain.levels; ++level) {
    bytes += static_cast<std::uint64_t>(mip_extent(chain.width, level)) *
             static_cast<std::uint64_t>(mip_extent(chain.height, level)) *
             static_cast<std::uint64_t>(chain.shape.dstBytesPerPixel);
  }
  return bytes;
}

/// Stages one face's chain from its level-0 texels into `out`: each level
/// below 0 box-filtered on the CPU from the level above. False, with a
/// log line, when a level's scratch allocation fails.
bool stage_face_chain(const TexelChain &chain, const void *pixels,
                      std::uint8_t *out) noexcept {
  const std::int32_t components =
      (chain.data == TexelData::F32) ? (chain.shape.srcBytesPerPixel / 4)
                                     : chain.shape.srcBytesPerPixel;
  const std::size_t texelBytes = client_texel_bytes(chain.data, components);
  std::unique_ptr<std::uint8_t[]> above{};
  const void *source = pixels;
  for (std::int32_t level = 0; level < chain.levels; ++level) {
    const std::int32_t levelWidth = mip_extent(chain.width, level);
    const std::int32_t levelHeight = mip_extent(chain.height, level);
    if (level > 0) {
      std::unique_ptr<std::uint8_t[]> texels(
          new (std::nothrow) std::uint8_t[static_cast<std::size_t>(levelWidth) *
                                          static_cast<std::size_t>(levelHeight) *
                                          texelBytes]);
      if ((texels == nullptr) ||
          !downsample_texels(chain.data, components, source,
                             mip_extent(chain.width, level - 1),
                             mip_extent(chain.height, level - 1), texels.get(),
                             chain.srgb)) {
        core::log_message(core::LogLevel::Error, "render_device",
                          "bgfx backend: out of memory generating a mip "
                          "chain; the texture is not created");
        return false;
      }
      above = std::move(texels);
      source = above.get();
    }
    stage_texels_into(chain.shape, levelWidth, levelHeight, source, out);
    out += static_cast<std::size_t>(levelWidth) *
           static_cast<std::size_t>(levelHeight) *
           static_cast<std::size_t>(chain.shape.dstBytesPerPixel);
  }
  return true;
}

/// Stages a texture's whole contents for its creation: for each face in
/// turn, level 0 from the client texels and every level below it down to
/// its last, tightly packed. That is the order bgfx reads a created
/// texture's data in.
///
/// The chain goes to bgfx with the texture's creation, its own path for
/// a texture's initial data on every backend, rather than as one update
/// per level, so a texture is never sampled with levels still unwritten.
///
/// Returns nullptr, with a log line, when the contents overflow bgfx's
/// 32-bit allocation limit or a level's scratch allocation fails.
const bgfx::Memory *stage_texel_chain(const TexelChain &chain) noexcept {
  const std::uint64_t faceBytes = chain_face_bytes(chain);
  const std::uint64_t totalBytes =
      faceBytes * static_cast<std::uint64_t>(chain.faceCount);
  if ((totalBytes == 0U) || (totalBytes > 0x7FFFFFFFU)) {
    core::log_message(core::LogLevel::Error, "render_device",
                      "bgfx backend: a texture's contents exceed the 2 GiB "
                      "staging limit");
    return nullptr;
  }
  // Staged into engine memory that bgfx frees through the reference's
  // release callback once uploaded, so a failure part-way frees it here.
  std::unique_ptr<std::uint8_t[]> staged(
      new (std::nothrow) std::uint8_t[static_cast<std::size_t>(totalBytes)]);
  if (staged == nullptr) {
    core::log_message(core::LogLevel::Error, "render_device",
                      "bgfx backend: out of memory staging a texture; it is "
                      "not created");
    return nullptr;
  }
  std::uint8_t *out = staged.get();
  for (std::int32_t face = 0; face < chain.faceCount; ++face) {
    const void *pixels = chain.facePixels[face];
    if (pixels == nullptr) {
      std::memset(out, 0, static_cast<std::size_t>(faceBytes));
    } else if (!stage_face_chain(chain, pixels, out)) {
      return nullptr;
    }
    out += faceBytes;
  }
  return bgfx::makeRef(staged.release(), static_cast<std::uint32_t>(totalBytes),
                       [](void *block, void *) noexcept {
                         delete[] static_cast<std::uint8_t *>(block);
                       });
}

/// Whether the device can sample `desc` as sRGB: U8 RGBA8 texels in a
/// format the device lists with sRGB support. A texture it cannot is
/// created linear, with one warning, so it still draws (lighter than
/// authored) rather than not at all.
bool srgb_texture_supported(const TextureDesc &desc) noexcept {
  const std::uint32_t formatCaps =
      bgfx::getCaps()->formats[bgfx::TextureFormat::RGBA8];
  const std::uint32_t needed = (desc.kind == TextureKind::Cube)
                                   ? BGFX_CAPS_FORMAT_TEXTURE_CUBE_SRGB
                                   : BGFX_CAPS_FORMAT_TEXTURE_2D_SRGB;
  if ((desc.format == TextureFormat::RGBA8) &&
      (desc.pixelData == TexelData::U8) && ((formatCaps & needed) != 0U)) {
    return true;
  }
  static bool warned = false;
  if (!warned) {
    warned = true;
    core::log_message(core::LogLevel::Warning, "render_device",
                      "bgfx backend: this device cannot sample the texture "
                      "as sRGB; colour textures are read as linear and look "
                      "lighter than authored");
  }
  return false;
}

} // namespace

/// Textures create can still make: the room left in the engine's table and
/// in bgfx's own, whichever is smaller.
std::uint32_t bgfx_texture_slots_free() noexcept {
  const std::size_t tableFree = device_context().textures.free_count();
  const bgfx::Caps *caps = bgfx::getCaps();
  const bgfx::Stats *stats = bgfx::getStats();
  std::size_t bgfxFree = tableFree;
  if ((caps != nullptr) && (stats != nullptr)) {
    const std::size_t limit = caps->limits.maxTextures;
    const std::size_t live = stats->numTextures;
    bgfxFree = (live < limit) ? (limit - live) : 0U;
  }
  return static_cast<std::uint32_t>((tableFree < bgfxFree) ? tableFree
                                                           : bgfxFree);
}

namespace {

/// Whether `desc` describes a texture the engine contract allows: a
/// format with a bgfx mapping (and a texel encoding when it carries
/// pixels), positive extents, a client-free array, an empty cpu-updatable
/// Tex2D, no client depth texels, a stencil format only with
/// caps.stencil, and a storage texture the device can write. False
/// records the drop.
bool texture_desc_valid(const TextureDesc &desc, const BgfxTexelUpload &shape,
                        bool hasPixels) noexcept {
  // The texel-encoding pairing only constrains actual uploads; empty
  // (render-target) creation just needs the format mapping.
  if ((hasPixels && !shape.valid) ||
      (shape.format == bgfx::TextureFormat::Count) || (desc.width <= 0) ||
      ((desc.kind != TextureKind::Cube) && (desc.height <= 0)) ||
      (desc.mipLevels < 0)) {
    drop_operation("create_texture: invalid descriptor");
    return false;
  }
  // Arrays are layered render targets (the shadow arrays); a client
  // upload has no per-layer shape in the descriptor, so it is rejected
  // rather than silently landing in layer 0.
  if ((desc.kind == TextureKind::Tex2DArray) &&
      ((desc.layers <= 0) || (desc.layers > 0xFFFF) || hasPixels)) {
    drop_operation("create_texture: invalid array descriptor");
    return false;
  }
  if (desc.cpuUpdatable && ((desc.kind != TextureKind::Tex2D) || hasPixels)) {
    // cpuUpdatable means "created empty, filled through update_texture":
    // initial pixels would make the bgfx texture immutable and every
    // later update a silent no-op.
    drop_operation("create_texture: invalid cpu-updatable descriptor");
    return false;
  }
  if (is_depth_format(desc.format) && hasPixels) {
    drop_operation("create_texture: depth formats take no client texels");
    return false;
  }
  if ((desc.format == TextureFormat::Depth24Stencil8) &&
      !device_context().device.caps.stencil) {
    drop_operation("create_texture: Depth24Stencil8 needs caps.stencil");
    return false;
  }
  return !desc.storage || storage_texture_allowed(desc, shape.format);
}

/// Whether this device can hold a texture shaped by `desc` now: array
/// support, a free table slot and extents within its limit. False
/// records the drop.
bool texture_fits_device(const TextureDesc &desc) noexcept {
  // bgfx validates array support itself, but a debug bgfx asserts rather
  // than returning an invalid handle, so the refusal happens here.
  if ((desc.kind == TextureKind::Tex2DArray) &&
      ((bgfx::getCaps()->supported & BGFX_CAPS_TEXTURE_2D_ARRAY) == 0U)) {
    drop_operation("create_texture: the device has no texture arrays");
    return false;
  }
  // Refused before bgfx creates it, so a full table costs no upload.
  if (bgfx_texture_slots_free() == 0U) {
    drop_operation("create_texture: table full");
    return false;
  }
  // Device dimension cap: an oversized request must soft-fail here (the
  // callers all have a fallback) instead of reaching the backend API —
  // D3D rejects >16384 with E_INVALIDARG and bgfx's own guard lets a
  // single oversized axis through (found on a 4K fullscreen drawable
  // by the one-row-per-tile culling texture).
  const auto maxDim =
      static_cast<std::int32_t>(bgfx::getCaps()->limits.maxTextureSize);
  if ((maxDim > 0) && ((desc.width > maxDim) || (desc.height > maxDim))) {
    drop_operation("create_texture: dimensions exceed device limit");
    return false;
  }
  return true;
}

/// The record a validated `desc` creates, before its bgfx handle, with
/// the mip count it may address; `outFullChain` receives the levels bgfx
/// allocates when any mips are asked for: the whole chain down to 1x1,
/// which creation data must fill.
BgfxTextureRecord texture_record(const TextureDesc &desc, bool hasPixels,
                                 std::int32_t *outFullChain) noexcept {
  BgfxTextureRecord record{};
  record.kind = desc.kind;
  record.format = desc.format;
  record.texel = desc.pixelData;
  record.width = desc.width;
  record.height =
      (desc.kind == TextureKind::Cube) ? desc.width : desc.height;
  record.layers = (desc.kind == TextureKind::Tex2DArray) ? desc.layers : 1;
  // Empty creation ("null for an empty target" per the contract) is the
  // render-target signal — bgfx requires RT/blit intent at creation
  // while the engine descriptor carries none — unless the descriptor
  // opts into the cpu-updatable usage, whose textures are created empty
  // precisely so bgfx keeps them mutable for update_texture.
  record.renderTarget = !hasPixels && !desc.cpuUpdatable;
  record.immutable = hasPixels;
  record.storage = desc.storage;
  std::int32_t fullChain = 1;
  for (std::int32_t extent = std::max(record.width, record.height); extent > 1;
       extent /= 2) {
    ++fullChain;
  }
  // mipLevels 0 asks for a generated chain; the record keeps the count
  // the caller may address, so an attachment past the last level is
  // refused here rather than by the backend.
  record.mipLevels =
      (desc.mipLevels == 1)
          ? 1
          : ((desc.mipLevels == 0) ? fullChain
                                   : std::min(desc.mipLevels, fullChain));
  *outFullChain = fullChain;
  return record;
}

/// The bgfx creation flags for `record`: its sampler state, storage and
/// render-target intent, and sRGB decoding when `srgb`.
std::uint64_t texture_flags(const TextureDesc &desc,
                            const BgfxTextureRecord &record,
                            bool srgb) noexcept {
  std::uint64_t flags = bgfx_sampler_flags(desc.filter, desc.wrap);
  if (desc.storage) {
    flags |= BGFX_TEXTURE_COMPUTE_WRITE;
  }
  if (srgb) {
    flags |= BGFX_TEXTURE_SRGB;
  }
  if (record.renderTarget) {
    flags |= BGFX_TEXTURE_RT;
    if (is_depth_format(desc.format)) {
      flags |= BGFX_TEXTURE_BLIT_DST;
    }
  }
  return flags;
}

/// Creates the bgfx texture for `desc`, with `contents` as its initial
/// data (null for none); the invalid handle when bgfx refuses it.
bgfx::TextureHandle create_bgfx_texture(const TextureDesc &desc,
                                        bgfx::TextureFormat::Enum format,
                                        std::uint64_t flags,
                                        const bgfx::Memory *contents) noexcept {
  const bool hasMips = (desc.mipLevels != 1);
  if (desc.kind == TextureKind::Cube) {
    return bgfx::createTextureCube(static_cast<std::uint16_t>(desc.width),
                                   hasMips, 1U, format, flags, contents);
  }
  // Tex2D and Tex2DArray share the creation entry point; the layer count
  // is the only difference.
  return bgfx::createTexture2D(
      static_cast<std::uint16_t>(desc.width),
      static_cast<std::uint16_t>(desc.height), hasMips,
      (desc.kind == TextureKind::Tex2DArray)
          ? static_cast<std::uint16_t>(desc.layers)
          : 1U,
      format, flags, contents);
}

} // namespace

DeviceTextureHandle bgfx_create_texture(const TextureDesc &desc) noexcept {
  const bool hasPixels = (desc.kind == TextureKind::Cube)
                             ? (desc.facePixels != nullptr)
                             : (desc.pixels != nullptr);
  const BgfxTexelUpload shape =
      bgfx_texel_upload(desc.format, desc.pixelData);
  if (!texture_desc_valid(desc, shape, hasPixels) ||
      !texture_fits_device(desc)) {
    return kInvalidDeviceTexture;
  }
  std::int32_t fullChain = 1;
  BgfxTextureRecord record = texture_record(desc, hasPixels, &fullChain);
  const bool srgb = desc.srgb && srgb_texture_supported(desc);
  const bgfx::Memory *contents = nullptr;
  if (hasPixels) {
    // bgfx cannot generate mips on the device, so the levels below 0 are
    // built from the client texels and go to bgfx with the creation.
    const bool cube = (desc.kind == TextureKind::Cube);
    const void *const single[1] = {desc.pixels};
    contents = stage_texel_chain(TexelChain{
        shape, desc.pixelData, srgb, desc.width, record.height,
        (desc.mipLevels != 1) ? fullChain : 1,
        cube ? desc.facePixels : single, cube ? 6 : 1});
    if (contents == nullptr) {
      return kInvalidDeviceTexture;
    }
  }
  record.handle = create_bgfx_texture(desc, shape.format,
                                      texture_flags(desc, record, srgb),
                                      contents);
  if (!bgfx::isValid(record.handle)) {
    core::log_message(core::LogLevel::Error, "render_device",
                      "bgfx backend: texture creation failed");
    return kInvalidDeviceTexture;
  }
  bgfx::TextureInfo size{};
  bgfx::calcTextureSize(size, static_cast<std::uint16_t>(record.width),
                        static_cast<std::uint16_t>(record.height), 1U,
                        desc.kind == TextureKind::Cube, record.mipLevels > 1,
                        static_cast<std::uint16_t>(record.layers),
                        shape.format);
  record.bytes = size.storageSize;
  const std::uint32_t value = device_context().textures.allocate(record);
  if (value == 0U) {
    bgfx::destroy(record.handle);
    drop_operation("create_texture: table full");
    return kInvalidDeviceTexture;
  }
  ++device_context().stats.liveTextures;
  device_context().stats.textureBytes += record.bytes;
  return DeviceTextureHandle{value};
}

void bgfx_update_texture(DeviceTextureHandle texture, const void *pixels,
                         std::int32_t width, std::int32_t height) noexcept {
  BgfxTextureRecord *record =
      device_context().textures.resolve(texture.value);
  if ((record == nullptr) || (pixels == nullptr) || (width <= 0) ||
      (height <= 0) || (width > record->width) ||
      (height > record->height)) {
    drop_operation("update_texture: stale handle or invalid rectangle");
    return;
  }
  if (record->renderTarget || (record->kind != TextureKind::Tex2D)) {
    drop_operation("update_texture: target or cube texture");
    return;
  }
  if (record->immutable) {
    // bgfx marks mem-created textures immutable and silently discards
    // their updates; dropping here makes the misuse visible — per-frame
    // data must be created cpuUpdatable instead.
    drop_operation("update_texture: immutable (created with pixels)");
    return;
  }
  const BgfxTexelUpload shape =
      bgfx_texel_upload(record->format, record->texel);
  const bgfx::Memory *mem = stage_texels(shape, width, height, pixels);
  if (mem == nullptr) {
    drop_operation("update_texture: staging overflow");
    return;
  }
  bgfx::updateTexture2D(
      record->handle, 0U, 0U, 0U, 0U, static_cast<std::uint16_t>(width),
      static_cast<std::uint16_t>(height), mem, kTightlyPackedPitch);
}

void bgfx_destroy_texture(DeviceTextureHandle texture) noexcept {
  if (texture.value == 0U) {
    return;
  }
  BgfxTextureRecord *record =
      device_context().textures.resolve(texture.value);
  if (record == nullptr) {
    return; // idempotent destroy
  }
  bgfx::destroy(record->handle);
  DeviceDebugStats &stats = device_context().stats;
  --stats.liveTextures;
  stats.textureBytes -= record->bytes;
  device_context().textures.release(texture.value);
}

void bgfx_bind_texture_slot(std::uint32_t slot,
                            DeviceTextureHandle texture) noexcept {
  BgfxDeviceContext &ctx = device_context();
  ++ctx.frameBinds;
  if (slot >= kMaxTextureSlots) {
    drop_operation("bind_texture_slot: slot out of range");
    return;
  }
  if (texture.value == 0U) {
    ctx.boundTextures[slot] = 0U;
    return;
  }
  if (ctx.textures.resolve(texture.value) == nullptr) {
    drop_operation("bind_texture_slot: stale texture");
    return;
  }
  // bgfx attaches textures per submit through the bound program's
  // sampler uniforms (apply_program_samplers); the slot contents are
  // recorded here.
  ctx.boundTextures[slot] = texture.value;
}

void fill_bgfx_texture_entries(RenderDevice *device) noexcept {
  device->create_texture = &bgfx_create_texture;
  device->update_texture = &bgfx_update_texture;
  device->destroy_texture = &bgfx_destroy_texture;
  device->texture_slots_free = &bgfx_texture_slots_free;
  device->bind_texture_slot = &bgfx_bind_texture_slot;
}

} // namespace engine::renderer::bgfx_backend
