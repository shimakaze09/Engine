// Renderer settings with a safe range: distance and height fog and the
// sizes of an image-based-light bake, and the calls that parse and clamp
// them into that range.
#pragma once

#include <cstdint>

#include "engine/math/vec3.h"

namespace engine::renderer {

/// Resolutions and mip counts for an IBL probe bake.
struct ReflectionProbeBakeSettings final {
  std::uint32_t prefilteredFaceSize = 128U;
  std::uint32_t prefilteredMipLevels = 5U;
  std::uint32_t irradianceFaceSize = 32U;
  std::uint32_t brdfLutSize = 512U;
};

/// Enumerates distance fog mode values used by the engine.
enum class DistanceFogMode : std::uint8_t {
  Off = 0,
  Linear = 1,
  Exp = 2,
  Exp2 = 3,
};

/// Distance fog: mode, range, density, and color.
struct DistanceFogSettings final {
  DistanceFogMode mode = DistanceFogMode::Exp2;
  float start = 25.0F;
  float end = 150.0F;
  float density = 0.01F;
  math::Vec3 color = math::Vec3(0.55F, 0.65F, 0.75F);
};

/// Height fog: base height, density, falloff, and step count.
struct HeightFogSettings final {
  bool enabled = true;
  float baseHeight = 0.0F;
  float density = 0.015F;
  float falloff = 0.08F;
  std::int32_t stepCount = 8;
};

/// A scene's own fog, from the runtime's Fog component (scene_fog.h).
struct SceneFog final {
  DistanceFogSettings distance{};
  HeightFogSettings height{};
};

/// Where a view's fog comes from, by r_fog_source: the scene's Fog
/// (none when it has none), the r_fog_* and r_height_fog_* cvars as a
/// debug override, or no fog at all.
enum class FogSource : std::uint8_t {
  Scene = 0,
  Cvars = 1,
  Off = 2,
};

/// Parses r_fog_source: "cvars" and "off" name theirs, anything else the
/// scene.
FogSource parse_fog_source(const char *text) noexcept;

/// Clamps and fills settings into a safe runtime range for reflection probe
/// bake settings.
ReflectionProbeBakeSettings normalize_reflection_probe_bake_settings(
    const ReflectionProbeBakeSettings &settings) noexcept;
/// Parses text into the engine representation for distance fog mode.
DistanceFogMode parse_distance_fog_mode(const char *mode) noexcept;
/// Parses text into the engine representation for distance fog color.
bool parse_distance_fog_color(const char *value, math::Vec3 *colorOut) noexcept;
/// Clamps and fills settings into a safe runtime range for distance fog
/// settings.
DistanceFogSettings
normalize_distance_fog_settings(const DistanceFogSettings &settings) noexcept;
/// Clamps and fills settings into a safe runtime range for height fog settings.
HeightFogSettings
normalize_height_fog_settings(const HeightFogSettings &settings) noexcept;

} // namespace engine::renderer
