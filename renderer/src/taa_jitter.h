// Declares the sub-pixel jitter temporal anti-aliasing draws each frame
// with: the Halton sequence its offsets come from and the projection that
// carries one. Plain math, apart from the pass, so it is testable alone.

#pragma once

#include <cstdint>

#include "engine/math/mat4.h"
#include "engine/math/vec2.h"

namespace engine::renderer {

/// Jitter positions before the sequence repeats: eight, as Unreal's
/// default temporal AA uses.
inline constexpr std::uint32_t kTaaJitterSamples = 8U;

/// The `index`-th element of the Halton sequence in `base` (a base under
/// 2 counts as 2): the digits of `index` mirrored about the radix point,
/// in (0, 1) for every index but 0, which is 0. Cannot fail.
float halton(std::uint32_t index, std::uint32_t base) noexcept;

/// The jitter of sequence position `frame`, as an offset in NDC for a
/// drawable `width` x `height` pixels: the Halton (2, 3) point of
/// (frame % kTaaJitterSamples) + 1, centred on the pixel, so every offset
/// lies within half a pixel. Zero for a size under one pixel.
math::Vec2 taa_jitter(std::uint32_t frame, int width, int height) noexcept;

/// `projection` with its image shifted by `jitterNdc`: the translation
/// applied after it, so a point's clip x and y move by the jitter times
/// its w. Cannot fail.
math::Mat4 jitter_projection(const math::Mat4 &projection,
                             const math::Vec2 &jitterNdc) noexcept;

} // namespace engine::renderer
