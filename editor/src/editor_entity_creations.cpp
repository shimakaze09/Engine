// Implements the creation menus' table (editor_entity_creations.h) and the
// creations that carry a component.

#include "editor_entity_creations.h"

#include "editor_session.h"

#include "engine/core/logging.h"
#include "engine/core/string_util.h"
#include "engine/editor/command_history.h"
#include "engine/editor/editor_camera.h"
#include "engine/math/quat.h"
#include "engine/math/transform.h"
#include "engine/renderer/camera.h"
#include "engine/runtime/world.h"

#include <cstdio>
#include <memory>
#include <new>
#include <utility>

namespace engine::editor {

namespace {

constexpr EntityCreation shape_row(const char *name,
                                   EditorPrimitive shape) noexcept {
  return {name,         CreationGroup::Object3D,
          Symbol::Mesh, EntityCreation::Kind::Primitive,
          shape,        ComponentEditType::Mesh,
          0.0F};
}

constexpr EntityCreation component_row(const char *name, CreationGroup group,
                                       Symbol symbol, ComponentEditType type,
                                       float height = 0.0F) noexcept {
  return {name,
          group,
          symbol,
          EntityCreation::Kind::Component,
          EditorPrimitive::Cube,
          type,
          height};
}

/// Above the head of someone standing where the light is made, whose ground
/// a default light's ten-metre reach still covers.
constexpr float kLightHeight = 3.0F;

constexpr EntityCreation kCreations[] = {
    {"Empty"},
    shape_row("Cube", EditorPrimitive::Cube),
    shape_row("Sphere", EditorPrimitive::Sphere),
    shape_row("Cylinder", EditorPrimitive::Cylinder),
    shape_row("Capsule", EditorPrimitive::Capsule),
    shape_row("Pyramid", EditorPrimitive::Pyramid),
    shape_row("Plane", EditorPrimitive::Plane),
    {"Camera", CreationGroup::Menu, Symbol::Camera,
     EntityCreation::Kind::Camera},
    component_row("Directional Light", CreationGroup::Light, Symbol::Sun,
                  ComponentEditType::Light, kLightHeight),
    component_row("Point Light", CreationGroup::Light, Symbol::Bulb,
                  ComponentEditType::PointLight, kLightHeight),
    component_row("Spot Light", CreationGroup::Light, Symbol::Spot,
                  ComponentEditType::SpotLight, kLightHeight),
    component_row("Sky Light", CreationGroup::Light, Symbol::Sky,
                  ComponentEditType::SkyLight, kLightHeight),
    component_row("Particle Emitter", CreationGroup::Effects, Symbol::Sparkle,
                  ComponentEditType::ParticleEmitter),
    component_row("Decal", CreationGroup::Effects, Symbol::Decal,
                  ComponentEditType::Decal),
    component_row("Fog", CreationGroup::Effects, Symbol::Fog,
                  ComponentEditType::Fog),
    component_row("Post Volume", CreationGroup::Effects, Symbol::Sliders,
                  ComponentEditType::PostVolume),
    // At eye level, where the reflections it captures are seen from.
    component_row("Reflection Probe", CreationGroup::Effects,
                  Symbol::Reflection, ComponentEditType::ReflectionProbe, 1.6F),
    component_row("Audio Source", CreationGroup::Menu, Symbol::Audio,
                  ComponentEditType::AudioSource),
};

/// `c` as a creation's name compares it: lower case, '_' as a space.
char folded(char c) noexcept { return (c == '_') ? ' ' : core::ascii_lower(c); }

bool names_match(const char *a, const char *b) noexcept {
  for (; (*a != '\0') && (folded(*a) == folded(*b)); ++a, ++b) {
  }
  return (*a == '\0') && (*b == '\0');
}

/// Runs a create command for an entity named `name` at `transform` carrying
/// `type` at its defaults; kInvalidEntity when it cannot be made, or cannot
/// be recorded for undo.
runtime::Entity create_with_component(const char *name,
                                      const runtime::Transform &transform,
                                      ComponentEditType type) noexcept {
  auto *command = allocate_command<EntityCreateCommand>();
  std::unique_ptr<ComponentEditSnapshot> values(new (std::nothrow)
                                                    ComponentEditSnapshot());
  if ((command == nullptr) || (values == nullptr)) {
    delete command;
    char message[160] = {};
    std::snprintf(message, sizeof(message),
                  "%s create refused: it could not be recorded for undo (out "
                  "of memory)",
                  name);
    core::log_message(core::LogLevel::Error, "editor", message);
    return runtime::kInvalidEntity;
  }
  *values = default_component_snapshot(runtime::kInvalidEntity, type);
  command->transform = transform;
  std::snprintf(command->name.name, sizeof(command->name.name), "%s", name);
  command->componentType = type;
  command->component = std::move(values);
  if (!editor_session().commandHistory.execute(command)) {
    return runtime::kInvalidEntity;
  }
  return editor_session().world->find_entity_by_persistent_id(
      command->persistentId);
}

/// Makes a creation that carries a component, `creation.height` above the
/// placement's point, or above the ground under the camera's focus.
runtime::Entity
execute_component_creation(const EntityCreation &creation,
                           const EntitySpawnPlacement &placement) noexcept {
  const runtime::World *const world = editor_session().world;
  if (world == nullptr) {
    return runtime::kInvalidEntity;
  }
  const renderer::CameraState camera =
      editor_camera_state(editor_session().editorCamera);
  runtime::Transform transform{};
  transform.position =
      math::Vec3(camera.target.x, creation.height, camera.target.z);
  if (!place_new_entity(*world, placement, creation.height, &transform)) {
    return runtime::kInvalidEntity;
  }
  return create_with_component(creation.name, transform, creation.component);
}

/// True when any alive entity carries a Camera component.
bool world_has_camera(const runtime::World &world) noexcept {
  bool found = false;
  world.for_each_alive([&](runtime::Entity entity) {
    found = found || world.has_camera_component(entity);
  });
  return found;
}

} // namespace

std::span<const EntityCreation> entity_creations() noexcept {
  return kCreations;
}

const EntityCreation *find_entity_creation(const char *name) noexcept {
  for (const EntityCreation &creation : kCreations) {
    if ((name != nullptr) && names_match(name, creation.name)) {
      return &creation;
    }
  }
  return nullptr;
}

runtime::Entity
execute_entity_creation(const EntityCreation &creation,
                        const EntitySpawnPlacement &placement) noexcept {
  switch (creation.kind) {
  case EntityCreation::Kind::Empty:
    return execute_entity_create(placement);
  case EntityCreation::Kind::Primitive:
    return execute_primitive_spawn(creation.primitive, placement);
  case EntityCreation::Kind::Component:
    return execute_component_creation(creation, placement);
  case EntityCreation::Kind::Camera:
    return execute_camera_create(placement);
  }
  return runtime::kInvalidEntity;
}

runtime::Entity
execute_camera_create(const EntitySpawnPlacement &placement) noexcept {
  const runtime::World *const world = editor_session().world;
  if (world == nullptr) {
    return runtime::kInvalidEntity;
  }
  // Unity's new-scene camera pose: up and back from what it looks at, so
  // the target is framed at once.
  const math::Vec3 lookOffset(0.0F, 2.0F, 5.0F);
  runtime::Transform transform{};
  if (!place_new_entity(*world, placement, 0.0F, &transform)) {
    return runtime::kInvalidEntity;
  }
  transform.position = math::add(transform.position, lookOffset);
  if (!math::look_rotation(math::sub(math::Vec3(), lookOffset),
                           math::Vec3(0.0F, 1.0F, 0.0F), &transform.rotation)) {
    return runtime::kInvalidEntity;
  }
  return create_with_component(world_has_camera(*world) ? "Camera"
                                                        : "Main Camera",
                               transform, ComponentEditType::Camera);
}

} // namespace engine::editor
