// Implements World's Post Process Volume accessors (world.h). A volume
// post_volume_is_valid refuses is never stored.

#include "engine/runtime/post_volume.h"
#include "engine/runtime/world.h"

#include "engine/core/logging.h"

#include "world_component_access.h"

namespace engine::runtime {

bool World::add_post_volume(Entity entity,
                            const PostVolumeComponent &component) noexcept {
  if (!post_volume_is_valid(component)) {
    core::log_message(core::LogLevel::Error, "world",
                      "add_post_volume: a negative or non-finite extent or "
                      "blend distance, or a weight outside [0, 1]; the "
                      "volume is unchanged");
    return false;
  }
  return static_cast<bool>(add_component_checked(m_postVolumes, entity,
                                                 component, "add_post_volume"));
}

bool World::remove_post_volume(Entity entity) noexcept {
  return remove_component_checked(m_postVolumes, entity, "remove_post_volume");
}

bool World::get_post_volume(Entity entity,
                            PostVolumeComponent *outComponent) const noexcept {
  return get_component_checked(m_postVolumes, entity, outComponent,
                               "get_post_volume");
}

PostVolumeComponent *World::get_post_volume_ptr(Entity entity) noexcept {
  return get_component_ptr_checked(m_postVolumes, entity);
}

const PostVolumeComponent *
World::get_post_volume_ptr(Entity entity) const noexcept {
  return get_component_ptr_checked(m_postVolumes, entity);
}

} // namespace engine::runtime
