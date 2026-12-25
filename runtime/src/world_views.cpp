// Implements World's accessors of what looks at the scene (world.h): its
// Cameras, the Spring Arms that place them, and its Scene Captures. One
// with a value it could not be used with is stored with the nearest it can,
// and a warning says which value that is.

#include "engine/runtime/world.h"

#include <cstddef>
#include <cstdio>

#include "engine/math/camera_lens.h"
#include "world_component_access.h"
#include "world_internal.h"

namespace engine::runtime {

namespace {

/// A number of a component, under the name a scene file has for it.
template <typename Component> struct Number final {
  const char *name = nullptr;
  float Component::*member = nullptr;
};

constexpr Number<CameraComponent> kCameraNumbers[] = {
    {"fovRadians", &CameraComponent::fovRadians},
    {"orthographicSize", &CameraComponent::orthographicSize},
    {"nearPlane", &CameraComponent::nearPlane},
    {"farPlane", &CameraComponent::farPlane},
    {"blendSpeed", &CameraComponent::blendSpeed}};

constexpr Number<SpringArmComponent> kArmNumbers[] = {
    {"lagSpeed", &SpringArmComponent::lagSpeed},
    {"collisionRadius", &SpringArmComponent::collisionRadius}};

constexpr Number<SceneCaptureComponent> kCaptureNumbers[] = {
    {"fovRadians", &SceneCaptureComponent::fovRadians},
    {"nearPlane", &SceneCaptureComponent::nearPlane},
    {"farPlane", &SceneCaptureComponent::farPlane}};

/// Warns of each of `numbers` that `call` was asked to store as in `asked`
/// and stored as in `kept`.
template <typename Component, std::size_t kCount>
void warn_of_changes(const char *call, PersistentId entity,
                     const Component &asked, const Component &kept,
                     const Number<Component> (&numbers)[kCount]) noexcept {
  for (const Number<Component> &number : numbers) {
    const float was = asked.*number.member;
    const float now = kept.*number.member;
    if (was == now) {
      continue;
    }
    char message[192] = {};
    std::snprintf(message, sizeof(message),
                  "%s changed %s from %g to %g, the nearest it can be used "
                  "with (entity %u)",
                  call, number.name, static_cast<double>(was),
                  static_cast<double>(now), entity);
    log_entity_warning(entity, message);
  }
}

} // namespace

bool World::add_scene_capture_component(
    Entity entity, const SceneCaptureComponent &component) noexcept {
  constexpr const char *kCall = "add_scene_capture_component";
  const SceneCaptureComponent kept = nearest_valid_capture(component);
  if (!math::camera_lens_is_valid(lens_of(kept))) {
    return refuse(core::FailureKind::InvalidArgument, kCall,
                  "rejected non-finite fields");
  }
  if (!add_component_checked(m_sceneCaptures, entity, kept, kCall)) {
    return false;
  }
  warn_of_changes(kCall, m_entityPersistentIds[entity.index], component, kept,
                  kCaptureNumbers);
  return true;
}

bool World::remove_scene_capture_component(Entity entity) noexcept {
  return remove_component_checked(m_sceneCaptures, entity,
                                  "remove_scene_capture_component");
}

bool World::get_scene_capture_component(
    Entity entity, SceneCaptureComponent *outComponent) const noexcept {
  return get_component_checked(m_sceneCaptures, entity, outComponent,
                               "get_scene_capture_component");
}

bool World::has_scene_capture_component(Entity entity) const noexcept {
  return is_valid_entity(entity) && m_sceneCaptures.contains(entity);
}

const SceneCaptureComponent *
World::scene_capture_at(std::size_t index) const noexcept {
  if (index >= m_sceneCaptures.count()) {
    return nullptr;
  }
  return &m_sceneCaptures.component_at(index);
}

Entity World::scene_capture_entity_at(std::size_t index) const noexcept {
  if (index >= m_sceneCaptures.count()) {
    return Entity{};
  }
  return m_sceneCaptures.entity_at(index);
}

std::int32_t
World::scene_capture_slot_for_entity(Entity entity) const noexcept {
  if (!is_valid_entity(entity)) {
    return -1;
  }

  std::int32_t enabledSlot = 0;
  for (std::size_t i = 0U; i < m_sceneCaptures.count(); ++i) {
    const SceneCaptureComponent &capture = m_sceneCaptures.component_at(i);
    if (!capture.enabled) {
      continue;
    }
    if (m_sceneCaptures.entity_at(i) == entity) {
      return enabledSlot;
    }
    ++enabledSlot;
  }
  return -1;
}

SceneCaptureComponent *
World::get_scene_capture_component_ptr(Entity entity) noexcept {
  return get_component_ptr_checked(m_sceneCaptures, entity);
}

const SceneCaptureComponent *
World::get_scene_capture_component_ptr(Entity entity) const noexcept {
  return get_component_ptr_checked(m_sceneCaptures, entity);
}

bool World::add_spring_arm(Entity entity,
                           const SpringArmComponent &component) noexcept {
  constexpr const char *kCall = "add_spring_arm";
  const SpringArmComponent kept = math::nearest_valid_spring_arm(component);
  if (!math::spring_arm_is_valid(kept)) {
    return refuse(core::FailureKind::InvalidArgument, kCall,
                  "rejected non-finite fields");
  }
  if (!add_component_checked(m_springArms, entity, kept, kCall)) {
    return false;
  }
  warn_of_changes(kCall, m_entityPersistentIds[entity.index], component, kept,
                  kArmNumbers);
  return true;
}

bool World::remove_spring_arm(Entity entity) noexcept {
  const bool removed =
      remove_component_checked(m_springArms, entity, "remove_spring_arm");
  // The spring arm places a same-entity Camera, the one producer of this
  // owner's CameraManager entry; the update passes only visit components
  // that still exist, so a removal must revoke the entry itself when no
  // Camera remains — otherwise the published camera outlives its producer
  // and keeps driving rendering, culling, and the audio listener from stale
  // state. With the Camera still present the entry stays: the component
  // path republishes (and keeps the slot's blend continuity) on the very
  // next update.
  if (removed && !m_cameraComponents.contains(entity)) {
    static_cast<void>(m_cameraManager.pop_camera(entity));
  }
  return removed;
}

bool World::get_spring_arm(Entity entity,
                           SpringArmComponent *outComponent) const noexcept {
  return get_component_checked(m_springArms, entity, outComponent,
                               "get_spring_arm");
}

bool World::has_spring_arm(Entity entity) const noexcept {
  if (!is_valid_entity(entity)) {
    return false;
  }
  return m_springArms.contains(entity);
}

SpringArmComponent *World::get_spring_arm_ptr(Entity entity) noexcept {
  return get_component_ptr_checked(m_springArms, entity);
}

const SpringArmComponent *
World::get_spring_arm_ptr(Entity entity) const noexcept {
  return get_component_ptr_checked(m_springArms, entity);
}

bool World::add_camera_component(Entity entity,
                                 const CameraComponent &component) noexcept {
  constexpr const char *kCall = "add_camera_component";
  if (!math::camera_projection_known(component.projection)) {
    char reason[64] = {};
    std::snprintf(reason, sizeof(reason), "rejected unknown projection %u",
                  static_cast<unsigned int>(component.projection));
    return refuse(core::FailureKind::InvalidArgument, kCall, reason);
  }
  const CameraComponent kept = math::nearest_valid_camera(component);
  if (!math::camera_is_valid(kept)) {
    return refuse(core::FailureKind::InvalidArgument, kCall,
                  "rejected non-finite fields");
  }
  if (!add_component_checked(m_cameraComponents, entity, kept, kCall)) {
    return false;
  }
  warn_of_changes(kCall, m_entityPersistentIds[entity.index], component, kept,
                  kCameraNumbers);
  return true;
}

bool World::remove_camera_component(Entity entity) noexcept {
  const bool removed = remove_component_checked(m_cameraComponents, entity,
                                                "remove_camera_component");
  // The Camera is what renders: a spring arm left on the entity only ever
  // placed it, and publishes nothing without it, so the entry goes with
  // the Camera whatever else the entity still has.
  if (removed) {
    static_cast<void>(m_cameraManager.pop_camera(entity));
  }
  return removed;
}

bool World::get_camera_component(Entity entity,
                                 CameraComponent *outComponent) const noexcept {
  return get_component_checked(m_cameraComponents, entity, outComponent,
                               "get_camera_component");
}

bool World::has_camera_component(Entity entity) const noexcept {
  if (!is_valid_entity(entity)) {
    return false;
  }
  return m_cameraComponents.contains(entity);
}

CameraComponent *World::get_camera_component_ptr(Entity entity) noexcept {
  return get_component_ptr_checked(m_cameraComponents, entity);
}

const CameraComponent *
World::get_camera_component_ptr(Entity entity) const noexcept {
  return get_component_ptr_checked(m_cameraComponents, entity);
}

} // namespace engine::runtime
