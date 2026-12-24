// Defines World's checked component access templates -- the phase- and
// liveness-guarded add, remove and copy-out every component accessor is
// built on -- for each translation unit that defines accessors, so a new
// component's accessors need not join world_components.cpp.

#pragma once

#include "engine/runtime/world.h"
#include "world_internal.h"

namespace engine::runtime {

template <typename Set, typename Component>
bool World::add_component_checked(Set &set, Entity entity,
                                  const Component &component,
                                  const char *label) noexcept {
  if (!check_component_mutation(entity, label)) {
    return false;
  }

  // The phase and the handle passed, so the set can only refuse for want
  // of a slot; a silent refusal here reads as a lost write upstream.
  return set.add(entity, component) || refuse_full(label);
}

template <typename Set>
bool World::remove_component_checked(Set &set, Entity entity,
                                     const char *label) noexcept {
  return check_component_mutation(entity, label) && set.remove(entity);
}

template <typename Set, typename Component>
bool World::get_component_checked(const Set &set, Entity entity, Component *out,
                                  const char *label) const noexcept {
  if (out == nullptr) {
    return false;
  }

  if (!is_valid_entity(entity)) {
    return refuse(core::FailureKind::NotFound, label,
                  "on stale or dead entity");
  }

  return set.get(entity, out);
}

} // namespace engine::runtime
