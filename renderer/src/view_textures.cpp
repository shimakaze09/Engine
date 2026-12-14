// Implements the view textures (view_textures.h):
// each view holds a fixed table of device textures, each with the
// lifetimes of the frame resources it backs, and a texture is handed to a
// new holder of its description whose lifetime overlaps none of them.

#include "view_textures.h"

#include "engine/core/logging.h"
#include "engine/renderer/render_device.h"
#include "engine/renderer/render_view.h"

#include <array>
#include <cstddef>
#include <cstdint>
#include <cstdio>

namespace engine::renderer {

namespace {

/// The holders one texture can have: the frame resources whose lifetimes
/// tile a frame without overlapping, which the engine's table keeps few.
constexpr std::size_t kMaxTextureHolders = 4U;

/// One device texture of a view and the lifetimes it is held for.
struct ViewTexture final {
  DeviceTextureHandle texture{};
  TextureDesc desc{};
  std::array<FrameResourceLifetime, kMaxTextureHolders> holders{};
  std::size_t holderCount = 0U;
};

using ViewTextures = std::array<ViewTexture, kMaxViewTextures>;

std::array<ViewTextures, kMaxRenderViews> g_viewTextures{};

/// Whether a texture made for `a` serves `b`: a texture is shared only as
/// a render target the passes make, which never carries texels.
bool same_description(const TextureDesc &a, const TextureDesc &b) noexcept {
  return (a.kind == b.kind) && (a.format == b.format) && (a.width == b.width) &&
         (a.height == b.height) && (a.layers == b.layers) &&
         (a.mipLevels == b.mipLevels) && (a.filter == b.filter) &&
         (a.wrap == b.wrap) && (a.pixelData == b.pixelData) &&
         (a.srgb == b.srgb) && (a.storage == b.storage) && !a.cpuUpdatable &&
         !b.cpuUpdatable && (a.pixels == nullptr) && (b.pixels == nullptr) &&
         (a.facePixels == nullptr) && (b.facePixels == nullptr);
}

bool lifetimes_overlap(FrameResourceLifetime a,
                       FrameResourceLifetime b) noexcept {
  // A lifetime nothing gave overlaps every other.
  return !a.used || !b.used || ((a.first <= b.last) && (b.first <= a.last));
}

/// Whether `entry` can take a holder for `lifetime` with `desc`.
bool can_share(const ViewTexture &entry, const TextureDesc &desc,
               FrameResourceLifetime lifetime) noexcept {
  if ((entry.texture == kInvalidDeviceTexture) ||
      (entry.holderCount == kMaxTextureHolders) ||
      !same_description(entry.desc, desc)) {
    return false;
  }
  for (std::size_t h = 0U; h < entry.holderCount; ++h) {
    if (lifetimes_overlap(entry.holders[h], lifetime)) {
      return false;
    }
  }
  return true;
}

/// A new texture for `lifetime` in a free entry of `textures`.
DeviceTextureHandle make_view_texture(ViewTextures &textures,
                                      const TextureDesc &desc,
                                      FrameResourceLifetime lifetime) noexcept {
  const RenderDevice *dev = render_device();
  if ((dev == nullptr) || (dev->create_texture == nullptr)) {
    return kInvalidDeviceTexture;
  }
  for (ViewTexture &entry : textures) {
    if (entry.texture != kInvalidDeviceTexture) {
      continue;
    }
    const DeviceTextureHandle texture = dev->create_texture(desc);
    if (texture != kInvalidDeviceTexture) {
      entry = ViewTexture{};
      entry.texture = texture;
      entry.desc = desc;
      entry.holders[0] = lifetime;
      entry.holderCount = 1U;
    }
    return texture;
  }
  core::log_message(core::LogLevel::Error, "pass_resources",
                    "a view holds as many textures as it can; the target "
                    "is not made");
  return kInvalidDeviceTexture;
}

/// Destroys `entry`'s texture and empties it.
void destroy_entry(ViewTexture &entry) noexcept {
  const RenderDevice *dev = render_device();
  if ((dev != nullptr) && (dev->destroy_texture != nullptr)) {
    dev->destroy_texture(entry.texture);
  }
  entry = ViewTexture{};
}

} // namespace

DeviceTextureHandle
acquire_view_texture(std::size_t view, const TextureDesc &desc,
                     FrameResourceLifetime lifetime) noexcept {
  if (view >= kMaxRenderViews) {
    return kInvalidDeviceTexture;
  }
  ViewTextures &textures = g_viewTextures[view];
  for (ViewTexture &entry : textures) {
    if (can_share(entry, desc, lifetime)) {
      entry.holders[entry.holderCount] = lifetime;
      ++entry.holderCount;
      return entry.texture;
    }
  }
  return make_view_texture(textures, desc, lifetime);
}

void release_view_texture(std::size_t view, DeviceTextureHandle texture,
                          FrameResourceLifetime lifetime) noexcept {
  if ((view >= kMaxRenderViews) || (texture == kInvalidDeviceTexture)) {
    return;
  }
  for (ViewTexture &entry : g_viewTextures[view]) {
    if (entry.texture != texture) {
      continue;
    }
    for (std::size_t h = 0U; h < entry.holderCount; ++h) {
      if (entry.holders[h] == lifetime) {
        entry.holders[h] = entry.holders[entry.holderCount - 1U];
        --entry.holderCount;
        break;
      }
    }
    if (entry.holderCount == 0U) {
      destroy_entry(entry);
    }
    return;
  }
}

std::size_t view_texture_count(std::size_t view) noexcept {
  if (view >= kMaxRenderViews) {
    return 0U;
  }
  std::size_t count = 0U;
  for (const ViewTexture &entry : g_viewTextures[view]) {
    if (entry.texture != kInvalidDeviceTexture) {
      ++count;
    }
  }
  return count;
}

void destroy_view_textures() noexcept {
  std::size_t leaked = 0U;
  for (ViewTextures &textures : g_viewTextures) {
    for (ViewTexture &entry : textures) {
      if (entry.texture != kInvalidDeviceTexture) {
        ++leaked;
        destroy_entry(entry);
      }
    }
  }
  if (leaked > 0U) {
    char message[128] = {};
    std::snprintf(message, sizeof(message),
                  "%zu view textures were never given back by their holders",
                  leaked);
    core::log_message(core::LogLevel::Warning, "pass_resources", message);
  }
}

} // namespace engine::renderer
