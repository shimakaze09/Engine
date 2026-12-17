// Implements the scene fog rules declared in scene_fog.h and World's Fog
// accessors (world.h). A Fog fog_is_valid refuses is never stored.

#include "engine/runtime/scene_fog.h"

#include <cmath>

#include "engine/core/logging.h"
#include "engine/runtime/world.h"

#include "world_component_access.h"

namespace engine::runtime {

namespace {

bool finite_non_negative(float value) noexcept {
  return std::isfinite(value) && (value >= 0.0F);
}

bool unit_colour(const math::Vec3 &colour) noexcept {
  const float channels[] = {colour.x, colour.y, colour.z};
  for (const float channel : channels) {
    if (!std::isfinite(channel) || (channel < 0.0F) || (channel > 1.0F)) {
      return false;
    }
  }
  return true;
}

} // namespace

bool fog_is_valid(const FogComponent &fog) noexcept {
  return (fog.distanceMode < kFogDistanceModeCount) &&
         finite_non_negative(fog.distanceStart) &&
         finite_non_negative(fog.distanceEnd) &&
         (fog.distanceEnd >= fog.distanceStart) &&
         finite_non_negative(fog.distanceDensity) && unit_colour(fog.color) &&
         std::isfinite(fog.heightBase) &&
         finite_non_negative(fog.heightDensity) &&
         finite_non_negative(fog.heightFalloff);
}

renderer::SceneFog scene_fog_settings(const FogComponent &fog) noexcept {
  renderer::SceneFog settings{};
  // FogComponent's modes are DistanceFogMode's values, in its order.
  settings.distance.mode =
      static_cast<renderer::DistanceFogMode>(fog.distanceMode);
  settings.distance.start = fog.distanceStart;
  settings.distance.end = fog.distanceEnd;
  settings.distance.density = fog.distanceDensity;
  settings.distance.color = fog.color;
  settings.height.enabled = fog.heightFog;
  settings.height.baseHeight = fog.heightBase;
  settings.height.density = fog.heightDensity;
  settings.height.falloff = fog.heightFalloff;
  return settings;
}

bool find_scene_fog(const World &world, renderer::SceneFog *out) noexcept {
  bool found = false;
  world.for_each<FogComponent>([&](Entity, const FogComponent &fog) noexcept {
    if (!found) {
      *out = scene_fog_settings(fog);
      found = true;
    }
  });
  return found;
}

static_assert(static_cast<std::uint32_t>(renderer::DistanceFogMode::Exp2) +
                      1U ==
                  kFogDistanceModeCount,
              "FogComponent's modes are DistanceFogMode's values");

bool World::add_fog(Entity entity, const FogComponent &component) noexcept {
  if (!fog_is_valid(component)) {
    core::log_message(core::LogLevel::Error, "world",
                      "add_fog: an unknown distance mode, a non-finite or "
                      "negative distance, density or falloff, an end before "
                      "its start, or a colour outside [0, 1]; the fog is "
                      "unchanged");
    return false;
  }
  return static_cast<bool>(
      add_component_checked(m_fogs, entity, component, "add_fog"));
}

bool World::remove_fog(Entity entity) noexcept {
  return remove_component_checked(m_fogs, entity, "remove_fog");
}

bool World::get_fog(Entity entity, FogComponent *outComponent) const noexcept {
  return get_component_checked(m_fogs, entity, outComponent, "get_fog");
}

const FogComponent *World::get_fog_ptr(Entity entity) const noexcept {
  return get_component_ptr_checked(m_fogs, entity);
}

FogComponent *World::get_fog_ptr(Entity entity) noexcept {
  return get_component_ptr_checked(m_fogs, entity);
}

} // namespace engine::runtime
