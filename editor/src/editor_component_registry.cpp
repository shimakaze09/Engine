// Implements the registry-generated ComponentEditType capture/apply/presence
// dispatch and the components' symbols declared in
// editor_component_registry.h.

#include "editor_component_registry.h"

#include "editor_session.h"
#include "engine/runtime/serialization_keys.h"

#include <cstring>

// The symbol of each registry row.
#define ENGINE_ICR_SYMBOL(Type) ENGINE_ICR_SYMBOL_##Type
#define ENGINE_ICR_SYMBOL_Transform Move
#define ENGINE_ICR_SYMBOL_RigidBody Physics
#define ENGINE_ICR_SYMBOL_Collider Collider
#define ENGINE_ICR_SYMBOL_MeshComponent Mesh
#define ENGINE_ICR_SYMBOL_NameComponent Entity
#define ENGINE_ICR_SYMBOL_LightComponent Sun
#define ENGINE_ICR_SYMBOL_ScriptComponent Script
#define ENGINE_ICR_SYMBOL_SpringArmComponent Link
#define ENGINE_ICR_SYMBOL_PointLightComponent Bulb
#define ENGINE_ICR_SYMBOL_SpotLightComponent Spot
#define ENGINE_ICR_SYMBOL_ReflectionProbeComponent Reflection
#define ENGINE_ICR_SYMBOL_SceneCaptureComponent Capture
#define ENGINE_ICR_SYMBOL_FoliagePatchComponent Foliage
#define ENGINE_ICR_SYMBOL_AnimationComponent Keyframe
#define ENGINE_ICR_SYMBOL_CameraComponent Camera
#define ENGINE_ICR_SYMBOL_SkyLightComponent Sky
#define ENGINE_ICR_SYMBOL_TagSetComponent Tag
#define ENGINE_ICR_SYMBOL_CharacterControllerComponent Person
#define ENGINE_ICR_SYMBOL_NavMeshSurfaceComponent Navmesh
#define ENGINE_ICR_SYMBOL_NavAgentComponent Route
#define ENGINE_ICR_SYMBOL_ScriptPropertiesComponent Variable
#define ENGINE_ICR_SYMBOL_AudioSourceComponent Audio
#define ENGINE_ICR_SYMBOL_ParticleEmitterComponent Sparkle
#define ENGINE_ICR_SYMBOL_MaterialSlotsComponent Material
#define ENGINE_ICR_SYMBOL_PostVolumeComponent Sliders
#define ENGINE_ICR_SYMBOL_DecalComponent Decal
#define ENGINE_ICR_SYMBOL_MeshScatterComponent Scatter
#define ENGINE_ICR_SYMBOL_FogComponent Fog

namespace engine::editor {

bool capture_component_snapshot(ComponentEditType type, runtime::Entity entity,
                                ComponentEditSnapshot *out) noexcept {
  runtime::World *const world = editor_session().world;
  if ((world == nullptr) || (out == nullptr)) {
    return false;
  }

  switch (type) {
#define ENGINE_ICR_CAPTURE_ROW(Type, Key, GetFn, AddFn, RemoveFn)              \
  case ComponentEditType::ENGINE_ICR_ALIAS(Type):                              \
    return world->GetFn(entity, &out->ENGINE_ICR_MEMBER(Type));
    ENGINE_PERSISTENT_COMPONENT_TABLE(ENGINE_ICR_CAPTURE_ROW)
#undef ENGINE_ICR_CAPTURE_ROW
  }
  return false;
}

bool apply_component_snapshot(ComponentEditType type, runtime::Entity entity,
                              bool exists,
                              const ComponentEditSnapshot &snapshot) noexcept {
  runtime::World *const world = editor_session().world;
  if ((world == nullptr) || !world->is_alive(entity)) {
    return false;
  }

  if (!exists) {
    switch (type) {
#define ENGINE_ICR_REMOVE_ROW(Type, Key, GetFn, AddFn, RemoveFn)               \
  case ComponentEditType::ENGINE_ICR_ALIAS(Type):                              \
    return world->RemoveFn(entity);
      ENGINE_PERSISTENT_COMPONENT_TABLE(ENGINE_ICR_REMOVE_ROW)
#undef ENGINE_ICR_REMOVE_ROW
    }
    return false;
  }

  switch (type) {
#define ENGINE_ICR_ADD_ROW(Type, Key, GetFn, AddFn, RemoveFn)                  \
  case ComponentEditType::ENGINE_ICR_ALIAS(Type):                              \
    return world->AddFn(entity, snapshot.ENGINE_ICR_MEMBER(Type));
    ENGINE_PERSISTENT_COMPONENT_TABLE(ENGINE_ICR_ADD_ROW)
#undef ENGINE_ICR_ADD_ROW
  }
  return false;
}

bool has_component_of_type(ComponentEditType type,
                           runtime::Entity entity) noexcept {
  ComponentEditSnapshot scratch{};
  return capture_component_snapshot(type, entity, &scratch);
}

bool find_component_edit_type(const char *sceneKey,
                              ComponentEditType *out) noexcept {
  struct Row final {
    const char *key;
    ComponentEditType type;
  };
#define ENGINE_ICR_KEY_ROW(Type, Key, GetFn, AddFn, RemoveFn)                  \
  Row{runtime::Key, ComponentEditType::ENGINE_ICR_ALIAS(Type)},
  static constexpr Row kRows[] = {
      ENGINE_PERSISTENT_COMPONENT_TABLE(ENGINE_ICR_KEY_ROW)};
#undef ENGINE_ICR_KEY_ROW
  for (const Row &row : kRows) {
    if ((sceneKey != nullptr) && (out != nullptr) &&
        (std::strcmp(sceneKey, row.key) == 0)) {
      *out = row.type;
      return true;
    }
  }
  return false;
}

Symbol component_symbol(ComponentEditType type) noexcept {
  switch (type) {
#define ENGINE_ICR_SYMBOL_ROW(Type, Key, GetFn, AddFn, RemoveFn)               \
  case ComponentEditType::ENGINE_ICR_ALIAS(Type):                              \
    return Symbol::ENGINE_ICR_SYMBOL(Type);
    ENGINE_PERSISTENT_COMPONENT_TABLE(ENGINE_ICR_SYMBOL_ROW)
#undef ENGINE_ICR_SYMBOL_ROW
  }
  return Symbol::Entity;
}

} // namespace engine::editor
