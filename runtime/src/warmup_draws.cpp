// Implements WarmupDraws (warmup_draws.h).

#include "warmup_draws.h"

#include <algorithm>
#include <cstdint>

#include "engine/math/mat4.h"
#include "engine/math/quat.h"
#include "engine/math/transform.h"
#include "engine/math/vec3.h"
#include "engine/renderer/material.h"

namespace engine::runtime {

namespace {

/// How far a draw stands from where it was a frame before, in metres.
constexpr float kStep = 0.01F;

/// The matrix that brings `mesh`'s box to the origin, `offset` metres along
/// x from it, a metre across its longest side and, when `mirrored`, turned
/// into its mirror image along x.
math::Mat4 fitted_matrix(const renderer::GpuMesh &mesh, float offset,
                         bool mirrored) noexcept {
  const math::Vec3 &half = mesh.boundsHalfExtents;
  const float across = 2.0F * std::max({half.x, half.y, half.z});
  const float size = (across > 0.0F) ? (1.0F / across) : 1.0F;
  const math::Vec3 scale(mirrored ? -size : size, size, size);
  const math::Vec3 &center = mesh.boundsCenter;
  const math::Vec3 position(offset - (center.x * scale.x),
                            -(center.y * scale.y), -(center.z * scale.z));
  return math::compose_trs(position, math::Quat(), scale);
}

renderer::DrawKey sort_key(const renderer::Material &material) noexcept {
  const std::uint64_t blended = renderer::material_is_transparent(material)
                                    ? renderer::kDrawKeyTransparentBit
                                    : 0U;
  return {blended | renderer::draw_key_shading_program_bits(
                        renderer::material_program_id(material))};
}

} // namespace

void WarmupDraws::clear() noexcept {
  m_scene.count = 0U;
  m_overlay.count = 0U;
}

bool WarmupDraws::add(const DrawKindSample &sample,
                      const renderer::GpuMesh &mesh) noexcept {
  if (kinds() >= kMaxKinds) {
    return false;
  }
  renderer::DrawCommand draw{};
  draw.sortKey = sort_key(sample.material);
  draw.mesh = sample.mesh;
  draw.section = sample.section;
  draw.material = sample.material;
  draw.skinPalette = sample.use.posed ? 0U : renderer::kInvalidSkinPalette;
  draw.passMask = sample.use.overlay
                      ? renderer::kPassOverlay
                      : static_cast<std::uint16_t>(renderer::kPassCamera |
                                                   renderer::kPassVelocity);
  draw.mirrored = sample.use.mirrored;
  draw.modelMatrix = fitted_matrix(mesh, 0.0F, draw.mirrored);
  draw.previousModelMatrix = fitted_matrix(mesh, kStep, draw.mirrored);
  // Draws of another wind frequency never share a batch, and without wind
  // it changes nothing else: this one stays alone beside the two that pair.
  renderer::DrawCommand alone = draw;
  alone.foliageWindFrequency = 2.0F * draw.foliageWindFrequency;
  (sample.use.overlay ? m_overlay : m_scene).insert(alone, draw);
  return true;
}

// The draws of a kind share their key, so the place found is always between
// two kinds.
void WarmupDraws::List::insert(const renderer::DrawCommand &alone,
                               const renderer::DrawCommand &paired) noexcept {
  const auto end = draws.begin() + static_cast<std::ptrdiff_t>(count);
  const auto at =
      std::upper_bound(draws.begin(), end, alone,
                       [](const renderer::DrawCommand &lhs,
                          const renderer::DrawCommand &rhs) noexcept {
                         return lhs.sortKey.value < rhs.sortKey.value;
                       });
  constexpr auto kAdded = static_cast<std::ptrdiff_t>(kDrawsPerKind);
  std::copy_backward(at, end, end + kAdded);
  *at = alone;
  std::fill(at + 1, at + kAdded, paired);
  count += kDrawsPerKind;
}

renderer::CommandBufferView WarmupDraws::List::view() const noexcept {
  return {draws.data(), static_cast<std::uint32_t>(count)};
}

} // namespace engine::runtime
