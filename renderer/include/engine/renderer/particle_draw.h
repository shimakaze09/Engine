// Declares what a render view's particle pass draws: billboard particles
// in batches, each batch one emitter's particles with its texture, blend,
// softness and texture sheet. The runtime fills a ParticleDrawList each
// frame from its particle simulation; the renderer sorts and draws it
// after the scene's surfaces, before post-processing.

#pragma once

#include <cstddef>
#include <cstdint>

#include "engine/math/vec3.h"
#include "engine/math/vec4.h"
#include "engine/renderer/texture_handle.h"

namespace engine::renderer {

/// One particle as the particle pass draws it, in the layout of the pass's
/// instance stream: three vec4s.
struct ParticleInstance final {
  /// World position (xyz) and billboard width in metres (w).
  math::Vec4 positionSize{};
  /// Linear RGBA; alpha is opacity.
  math::Vec4 color{};
  /// Rotation in the view plane in radians (x) and texture sheet cell,
  /// row-major from the top left (y); z and w are unused.
  math::Vec4 rotationFrame{};
};

/// How a batch's particles combine with what is behind them.
enum class ParticleBlendMode : std::uint8_t {
  /// Over what is behind by alpha, drawn far to near.
  Alpha = 0,
  /// Added to what is behind, scaled by alpha, in any order.
  Additive = 1,
};

/// One emitter's particles: instances [firstInstance, firstInstance +
/// instanceCount) of the list, and how they draw.
struct ParticleBatch final {
  /// The texture each particle shows; invalid draws a soft round dot.
  TextureHandle texture{};
  ParticleBlendMode blend = ParticleBlendMode::Alpha;
  /// Distance over which a particle fades where it meets opaque geometry,
  /// in metres; 0 is a hard edge.
  float softness = 0.0F;
  /// Texture sheet layout; 1 x 1 shows the whole texture.
  std::uint32_t sheetColumns = 1U;
  std::uint32_t sheetRows = 1U;
  /// Where the batch is, for ordering batches far to near.
  math::Vec3 center{};
  std::uint32_t firstInstance = 0U;
  std::uint32_t instanceCount = 0U;
};

/// A frame's particles: batches indexing one instance array. Both arrays
/// are the caller's and must outlive the flush that draws them.
struct ParticleDrawList final {
  const ParticleBatch *batches = nullptr;
  std::size_t batchCount = 0U;
  const ParticleInstance *instances = nullptr;
  std::size_t instanceCount = 0U;
};

} // namespace engine::renderer
