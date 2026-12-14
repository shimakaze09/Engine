// Implements the bgfx backend's render-target entries: validating and
// attaching a target's textures to a bgfx frame buffer, giving a new
// target defined contents, recording the formats it was made with for the
// passes that declare them, and destroying it.

#include "render_device_bgfx_context.h"

#include "engine/core/logging.h"

#include <bgfx/bgfx.h>

#include <algorithm>
#include <cstdint>

namespace engine::renderer::bgfx_backend {

namespace {

/// Gives a new target defined contents: every colour attachment cleared to
/// transparent black and its depth to the far plane, over the whole
/// target, in a view of its own ahead of any pass that binds it; nothing
/// for a target whose first pass writes it all. A
/// created target's memory holds nothing defined until it is written, and
/// a pass that renders it a tile at a time (the shadow cascade atlas) only
/// clears what it draws; on Direct3D 12 the cascade atlas's first render
/// read a sunlit face as shadowed until the atlas was rendered again
/// (engine_integration_shadow_cache_far_cascade_gpu on WARP), as a target
/// whose first write is not a full clear may. Unreal's render targets
/// clear on their first use for the same reason.
void clear_new_render_target(const RenderTargetDesc &desc,
                             bgfx::FrameBufferHandle frameBuffer,
                             std::int32_t width, std::int32_t height) noexcept {
  std::uint16_t view = 0U;
  if (desc.firstPassWritesAll || !claim_sequential_view(frameBuffer, &view)) {
    return;
  }
  std::uint16_t flags = BGFX_CLEAR_NONE;
  if (desc.colorCount > 0U) {
    flags = static_cast<std::uint16_t>(flags | BGFX_CLEAR_COLOR);
  }
  if (desc.depth.texture.value != 0U) {
    flags = static_cast<std::uint16_t>(flags | BGFX_CLEAR_DEPTH);
  }
  bgfx::setViewRect(view, 0U, 0U, static_cast<std::uint16_t>(width),
                    static_cast<std::uint16_t>(height));
  bgfx::setViewClear(view, flags, 0x00000000U, 1.0F, 0U);
  bgfx::touch(view);
}

/// The bgfx attachments a target is assembled from, and the extent the
/// first one fixed: every attachment renders at one extent.
struct TargetAttachments final {
  bgfx::Attachment items[kMaxColorAttachments + 1U] = {};
  std::uint8_t count = 0U;
  std::int32_t width = 0;
  std::int32_t height = 0;
};

/// Whether `attachment` addresses a face, level and layer `texture` holds.
bool addresses_held_subresource(
    const BgfxTextureRecord &texture,
    const RenderTargetAttachment &attachment) noexcept {
  const bool wantsFace = (texture.kind == TextureKind::Cube);
  if (wantsFace == (attachment.face == CubeFace::None)) {
    return false;
  }
  // The face selector is narrowed into bgfx's layer slot, so a value cast
  // from outside the enumeration must stop here.
  const auto face = static_cast<std::int32_t>(attachment.face);
  if (wantsFace && ((face < 0) || (face > 5))) {
    return false;
  }
  // Only a level the texture holds can be a target; the record's count
  // is the clamped allocation, so this is the backend's real bound.
  if ((attachment.mipLevel < 0) || (attachment.mipLevel >= texture.mipLevels)) {
    return false;
  }
  // Layer selects a Tex2DArray slice; cubes address by face and every
  // other kind must leave it 0 so a typo cannot silently alias.
  if (texture.kind != TextureKind::Tex2DArray) {
    return attachment.layer == 0;
  }
  return (attachment.layer >= 0) && (attachment.layer < texture.layers);
}

/// Appends `attachment` to `out` and reports its texture's format, or
/// drops the operation as `what` and returns false when the texture is not
/// a render target, the subresource is not held, or its extent differs
/// from the attachments before it.
bool append_attachment(BgfxDeviceContext &ctx,
                       const RenderTargetAttachment &attachment,
                       const char *what, TargetAttachments *out,
                       TextureFormat *format) noexcept {
  const BgfxTextureRecord *texture =
      ctx.textures.resolve(attachment.texture.value);
  if ((texture == nullptr) || !texture->renderTarget ||
      !addresses_held_subresource(*texture, attachment)) {
    drop_operation(what);
    return false;
  }
  const std::int32_t width = std::max(1, texture->width >> attachment.mipLevel);
  const std::int32_t height =
      std::max(1, texture->height >> attachment.mipLevel);
  if (out->count == 0U) {
    out->width = width;
    out->height = height;
  } else if ((width != out->width) || (height != out->height)) {
    drop_operation(what);
    return false;
  }
  const auto layer = static_cast<std::uint16_t>(
      (texture->kind == TextureKind::Cube)
          ? static_cast<std::int32_t>(attachment.face)
          : attachment.layer);
  out->items[out->count].init(texture->handle, bgfx::Access::Write, layer, 1U,
                              static_cast<std::uint16_t>(attachment.mipLevel),
                              BGFX_RESOLVE_NONE);
  ++out->count;
  *format = texture->format;
  return true;
}

/// Appends every attachment `desc` names, recording their formats in
/// `formats`; false when one is refused.
bool append_attachments(BgfxDeviceContext &ctx, const RenderTargetDesc &desc,
                        TargetAttachments *out,
                        TargetFormats *formats) noexcept {
  for (std::size_t i = 0U; i < desc.colorCount; ++i) {
    if (!append_attachment(ctx, desc.colors[i],
                           "create_render_target: invalid color attachment",
                           out, &formats->colors[i])) {
      return false;
    }
  }
  formats->colorCount = desc.colorCount;
  if (desc.depth.texture.value == 0U) {
    return true;
  }
  formats->hasDepth = true;
  return append_attachment(ctx, desc.depth,
                           "create_render_target: invalid depth attachment",
                           out, &formats->depth);
}

RenderTargetHandle
bgfx_create_render_target(const RenderTargetDesc &desc) noexcept {
  BgfxDeviceContext &ctx = device_context();
  if ((desc.colorCount > kMaxColorAttachments) ||
      ((desc.colorCount == 0U) && (desc.depth.texture.value == 0U))) {
    drop_operation("create_render_target: invalid attachment set");
    return RenderTargetHandle{};
  }
  TargetAttachments attachments{};
  BgfxTargetRecord record{};
  if (!append_attachments(ctx, desc, &attachments, &record.formats)) {
    return RenderTargetHandle{};
  }
  record.depthTexture = desc.depth.texture.value;
  record.width = attachments.width;
  record.height = attachments.height;
  record.handle =
      bgfx::createFrameBuffer(attachments.count, attachments.items, false);
  if (!bgfx::isValid(record.handle)) {
    core::log_message(core::LogLevel::Error, "render_device",
                      "bgfx backend: frame buffer creation failed");
    return RenderTargetHandle{};
  }
  const std::uint32_t value = ctx.targets.allocate(record);
  if (value == 0U) {
    bgfx::destroy(record.handle);
    drop_operation("create_render_target: table full");
    return RenderTargetHandle{};
  }
  clear_new_render_target(desc, record.handle, record.width, record.height);
  return RenderTargetHandle{value};
}

void bgfx_destroy_render_target(RenderTargetHandle target) noexcept {
  if (target.value == 0U) {
    return;
  }
  BgfxTargetRecord *record = device_context().targets.resolve(target.value);
  if (record == nullptr) {
    return; // idempotent destroy
  }
  bgfx::destroy(record->handle);
  device_context().targets.release(target.value);
}

bool bgfx_target_formats(RenderTargetHandle target,
                         TargetFormats *out) noexcept {
  const BgfxTargetRecord *record =
      (target.value != 0U) ? device_context().targets.resolve(target.value)
                           : nullptr;
  if ((record == nullptr) || (out == nullptr)) {
    return false;
  }
  *out = record->formats;
  return true;
}

} // namespace

void fill_bgfx_target_entries(RenderDevice *device) noexcept {
  device->create_render_target = &bgfx_create_render_target;
  device->destroy_render_target = &bgfx_destroy_render_target;
  device->target_formats = &bgfx_target_formats;
}

} // namespace engine::renderer::bgfx_backend
