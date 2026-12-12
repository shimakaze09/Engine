// Implements the temporal anti-aliasing jitter declared in taa_jitter.h.

#include "taa_jitter.h"

namespace engine::renderer {

float halton(std::uint32_t index, std::uint32_t base) noexcept {
  const std::uint32_t radix = (base < 2U) ? 2U : base;
  const float step = 1.0F / static_cast<float>(radix);
  float result = 0.0F;
  float fraction = 1.0F;
  for (std::uint32_t i = index; i > 0U; i /= radix) {
    fraction *= step;
    result += fraction * static_cast<float>(i % radix);
  }
  return result;
}

math::Vec2 taa_jitter(std::uint32_t frame, int width, int height) noexcept {
  if ((width < 1) || (height < 1)) {
    return math::Vec2{};
  }
  const std::uint32_t index = (frame % kTaaJitterSamples) + 1U;
  // A pixel is 2 / size wide in NDC; the Halton point in (0, 1) is centred
  // on it.
  return math::Vec2((halton(index, 2U) - 0.5F) * 2.0F /
                        static_cast<float>(width),
                    (halton(index, 3U) - 0.5F) * 2.0F /
                        static_cast<float>(height));
}

math::Mat4 jitter_projection(const math::Mat4 &projection,
                             const math::Vec2 &jitterNdc) noexcept {
  math::Mat4 out = projection;
  for (math::Vec4 &column : out.columns) {
    column.x += jitterNdc.x * column.w;
    column.y += jitterNdc.y * column.w;
  }
  return out;
}

} // namespace engine::renderer
