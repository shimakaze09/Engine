// Declares the one rule the depth-only and velocity passes share for an
// alpha-mask surface: which opacity mask they discard against, so a
// cut-out casts no shadow and keeps the motion of what is seen through
// it, as the lit passes cut it.

#pragma once

#include "engine/renderer/material.h"
#include "engine/renderer/render_device.h"
#include "engine/renderer/texture_loader.h"

namespace engine::renderer {

/// The opacity mask a pass that draws `material` without shading
/// discards against: its opacity texture in mask mode, else invalid,
/// which draws the full silhouette, as anything but mask mode, and mask
/// mode with no mask texture, which the lit passes never cut either.
/// Cannot fail.
inline DeviceTextureHandle
alpha_mask_texture(const Material &material) noexcept {
  if ((material.alphaMode != AlphaMode::Mask) ||
      (material.opacityTexture == kInvalidTextureHandle)) {
    return kInvalidDeviceTexture;
  }
  return texture_device_handle(material.opacityTexture);
}

} // namespace engine::renderer
