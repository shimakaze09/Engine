// Implements World's decal accessors (world.h) and the decal rule
// (decal.h). A decal decal_is_valid refuses is never stored.

#include "engine/runtime/decal.h"
#include "engine/runtime/world.h"

#include <cmath>

#include "engine/core/logging.h"

#include "world_component_access.h"

namespace engine::runtime {

bool decal_is_valid(const DecalComponent &decal) noexcept {
  const float sides[3] = {decal.size.x, decal.size.y, decal.size.z};
  for (const float side : sides) {
    if (!std::isfinite(side) || (side <= 0.0F)) {
      return false;
    }
  }
  return true;
}

bool World::add_decal(Entity entity, const DecalComponent &component) noexcept {
  if (!decal_is_valid(component)) {
    core::log_message(core::LogLevel::Error, "world",
                      "add_decal: a side of the box is not positive and "
                      "finite; the decal is unchanged");
    return false;
  }
  return static_cast<bool>(
      add_component_checked(m_decals, entity, component, "add_decal"));
}

bool World::remove_decal(Entity entity) noexcept {
  return remove_component_checked(m_decals, entity, "remove_decal");
}

bool World::get_decal(Entity entity,
                      DecalComponent *outComponent) const noexcept {
  return get_component_checked(m_decals, entity, outComponent, "get_decal");
}

DecalComponent *World::get_decal_ptr(Entity entity) noexcept {
  return get_component_ptr_checked(m_decals, entity);
}

} // namespace engine::runtime
