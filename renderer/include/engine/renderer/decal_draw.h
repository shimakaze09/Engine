// Declares what a render view's decal pass draws: boxes that each cover
// the opaque surfaces inside them with a colour and an optional texture.
// The runtime fills a DecalDrawList each frame from the World's decals;
// the deferred path draws it into the G-buffer's albedo after the opaque
// surfaces and before they are lit, so a decal is lit as the surface is.

#pragma once

#include <cstddef>
#include <cstdint>

#include "engine/math/mat4.h"
#include "engine/math/vec4.h"
#include "engine/renderer/texture_handle.h"

namespace engine::renderer {

/// One decal as the decal pass draws it.
struct DecalDraw final {
  /// The unit box [-0.5, 0.5] on each axis to world space, the decal's
  /// size folded in, and its inverse. The box projects down its -Y axis:
  /// a surface point at box coordinates (x, y, z) takes the texture at
  /// U = x + 0.5 and V = z + 0.5.
  math::Mat4 boxToWorld{};
  math::Mat4 worldToBox{};
  /// Linear RGB, and the opacity it covers the surface's albedo with.
  math::Vec4 color{1.0F, 1.0F, 1.0F, 1.0F};
  /// Multiplies the colour, alpha included; invalid uses the colour
  /// alone.
  TextureHandle texture = kInvalidTextureHandle;
  /// The render layers it covers: a surface on none of them is left as
  /// it is.
  std::uint32_t layers = 0xFFFFFFFFU;
};

/// A frame's decals, drawn in order, each over the ones before it. The
/// array is the caller's and must outlive the flush that draws it.
struct DecalDrawList final {
  const DecalDraw *decals = nullptr;
  std::size_t count = 0U;
};

} // namespace engine::renderer
