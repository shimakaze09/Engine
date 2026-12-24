// Implements the forward path's per-draw light selection
// (command_buffer_flush_internal.h): which point and spot lights fill the
// forward program's fixed arrays for a draw, and which directional lights
// reach it, by the draw's bounds and render layers against each light's
// range and culling mask.

#include "command_buffer_flush_internal.h"

#include <algorithm>
#include <array>
#include <cstddef>
#include <cstdint>

#include "engine/math/sphere.h"
#include "engine/math/vec3.h"
#include "engine/renderer/scene_lights.h"

namespace engine::renderer {

namespace {

/// Every light of a kind whose culling mask reaches the draw's layers, in
/// scene order, when the program holds them all; otherwise the ones whose
/// range also reaches the draw's sphere, nearest its centre first, ties by
/// index.
template <typename Light>
std::size_t select_reaching(const Light *lights, std::size_t count,
                            std::size_t limit, const ForwardDrawReach &reach,
                            std::uint32_t *out) noexcept {
  std::array<std::uint32_t, kMaxPointLights> order{};
  const std::size_t total = std::min(count, order.size());
  std::size_t candidates = 0U;
  for (std::size_t i = 0U; i < total; ++i) {
    if ((lights[i].layers & reach.layers) != 0U) {
      order[candidates++] = static_cast<std::uint32_t>(i);
    }
  }
  if (candidates <= limit) {
    std::copy_n(order.data(), candidates, out);
    return candidates;
  }
  const math::Sphere drawn{reach.center, reach.radius};
  std::array<float, kMaxPointLights> distSq{};
  std::size_t reaching = 0U;
  for (std::size_t c = 0U; c < candidates; ++c) {
    const std::uint32_t i = order[c];
    const math::Sphere range{lights[i].position, lights[i].radius};
    if ((range.radius > 0.0F) && math::sphere_intersects_sphere(range, drawn)) {
      order[reaching++] = i;
      distSq[i] = math::length_sq(math::sub(range.center, drawn.center));
    }
  }
  const std::size_t selected = std::min(reaching, limit);
  std::partial_sort(order.data(), order.data() + selected,
                    order.data() + reaching,
                    [&](std::uint32_t lhs, std::uint32_t rhs) noexcept {
                      const float dl = distSq[lhs];
                      const float dr = distSq[rhs];
                      return (dl < dr) || ((dl == dr) && (lhs < rhs));
                    });
  std::copy_n(order.data(), selected, out);
  return selected;
}

} // namespace

bool operator==(const ForwardLightSelection &a,
                const ForwardLightSelection &b) noexcept {
  return (a.pointCount == b.pointCount) && (a.spotCount == b.spotCount) &&
         (a.directionalReach == b.directionalReach) &&
         std::equal(a.point.begin(),
                    a.point.begin() + static_cast<std::ptrdiff_t>(a.pointCount),
                    b.point.begin()) &&
         std::equal(a.spot.begin(),
                    a.spot.begin() + static_cast<std::ptrdiff_t>(a.spotCount),
                    b.spot.begin());
}

ForwardLightSelection
select_forward_lights_for_bounds(const SceneLightData &lights,
                                 const ForwardDrawReach &reach) noexcept {
  ForwardLightSelection selection{};
  selection.pointCount =
      select_reaching(lights.pointLights.data(),
                      std::min(lights.pointLightCount, kMaxPointLights),
                      kForwardMaxPointLights, reach, selection.point.data());
  selection.spotCount = select_reaching(
      lights.spotLights.data(), std::min(lights.spotLightCount, kMaxSpotLights),
      kForwardMaxSpotLights, reach, selection.spot.data());
  selection.directionalReach = 0U;
  const std::size_t dirCount =
      std::min(lights.directionalLightCount, kMaxDirectionalLights);
  for (std::size_t i = 0U; i < dirCount; ++i) {
    if ((lights.directionalLights[i].layers & reach.layers) != 0U) {
      selection.directionalReach |= 1U << i;
    }
  }
  return selection;
}

} // namespace engine::renderer
