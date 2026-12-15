// The lights a frame uploads: directional, point and spot lights gathered
// from the world, with the per-frame capacity of each.
#pragma once

#include <array>
#include <cstddef>
#include <cstdint>

#include "engine/math/vec3.h"

namespace engine::renderer {

// Scene light data collected from ECS each frame.
static constexpr std::size_t kMaxDirectionalLights = 4U;
static constexpr std::size_t kMaxPointLights = 128U;
static constexpr std::size_t kMaxSpotLights = 64U;

/// One directional light in the frame's light upload.
struct DirectionalLightData final {
  math::Vec3 direction{};
  math::Vec3 color{};
  float intensity = 0.0F;
  /// The render layers the light reaches (the light's culling mask).
  std::uint32_t layers = 0xFFFFFFFFU;
};

/// One point light in the frame's light upload.
struct PointLightData final {
  math::Vec3 position{};
  math::Vec3 color{};
  float intensity = 0.0F;
  float radius = 10.0F;
  bool castShadow = false;
  /// The render layers the light reaches (the light's culling mask).
  std::uint32_t layers = 0xFFFFFFFFU;
};

/// One spot light in the frame's light upload.
struct SpotLightData final {
  math::Vec3 position{};
  math::Vec3 direction{};
  math::Vec3 color{};
  float intensity = 0.0F;
  float radius = 10.0F;
  float innerConeAngle = 0.3491F; // ~20 degrees
  float outerConeAngle = 0.5236F; // ~30 degrees
  bool castShadow = false;
  /// The render layers the light reaches (the light's culling mask).
  std::uint32_t layers = 0xFFFFFFFFU;
};

/// All lights collected from the world for one frame.
struct SceneLightData final {
  std::array<DirectionalLightData, kMaxDirectionalLights> directionalLights{};
  std::size_t directionalLightCount = 0U;
  std::array<PointLightData, kMaxPointLights> pointLights{};
  std::size_t pointLightCount = 0U;
  std::array<SpotLightData, kMaxSpotLights> spotLights{};
  std::size_t spotLightCount = 0U;
};

} // namespace engine::renderer
