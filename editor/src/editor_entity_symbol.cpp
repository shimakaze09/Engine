// Implements the entity and component symbol choices declared in
// editor_entity_symbol.h.

#include "editor_entity_symbol.h"

#include "editor_component_registry.h"

namespace engine::editor {

Symbol entity_type_symbol(const EntityTypeFacts &facts) noexcept {
  if (facts.camera) {
    return Symbol::Camera;
  }
  if (facts.directionalLight) {
    return Symbol::Sun;
  }
  if (facts.pointLight) {
    return Symbol::Bulb;
  }
  if (facts.spotLight) {
    return Symbol::Spot;
  }
  if (facts.mesh) {
    return Symbol::Mesh;
  }
  if (facts.script) {
    return Symbol::Script;
  }
  return Symbol::Entity;
}

Symbol component_symbol(ComponentEditType type) noexcept {
  // No default: -Wswitch under -Werror refuses a component left out.
  switch (type) {
  case ComponentEditType::Transform:
    return Symbol::Move;
  case ComponentEditType::RigidBody:
    return Symbol::Physics;
  case ComponentEditType::Collider:
    return Symbol::Collider;
  case ComponentEditType::Mesh:
    return Symbol::Mesh;
  case ComponentEditType::Name:
    return Symbol::Entity;
  case ComponentEditType::Light:
  case ComponentEditType::SkyLight:
    return Symbol::Sun;
  case ComponentEditType::Script:
    return Symbol::Script;
  case ComponentEditType::SpringArm:
    return Symbol::Link;
  case ComponentEditType::PointLight:
    return Symbol::Bulb;
  case ComponentEditType::SpotLight:
    return Symbol::Spot;
  case ComponentEditType::ReflectionProbe:
  case ComponentEditType::MaterialSlots:
  case ComponentEditType::Decal:
    return Symbol::Material;
  case ComponentEditType::SceneCapture:
  case ComponentEditType::Camera:
  case ComponentEditType::PostVolume:
    return Symbol::Camera;
  case ComponentEditType::FoliagePatch:
  case ComponentEditType::MeshScatter:
    return Symbol::Foliage;
  case ComponentEditType::Fog:
    return Symbol::Smooth;
  case ComponentEditType::Animation:
    return Symbol::Keyframe;
  case ComponentEditType::Tags:
    return Symbol::Filter;
  case ComponentEditType::CharacterController:
    return Symbol::Person;
  case ComponentEditType::NavMeshSurface:
    return Symbol::Grid;
  case ComponentEditType::NavAgent:
    return Symbol::Navmesh;
  case ComponentEditType::ScriptProperties:
    return Symbol::Variable;
  case ComponentEditType::AudioSource:
    return Symbol::Audio;
  case ComponentEditType::ParticleEmitter:
    return Symbol::Sparkle;
  }
  return Symbol::Entity;
}

Symbol asset_type_symbol(content::AssetTypeTag type) noexcept {
  // No default: -Wswitch under -Werror refuses an asset type left out.
  switch (type) {
  case content::AssetTypeTag::Mesh:
    return Symbol::Mesh;
  case content::AssetTypeTag::Texture:
    return Symbol::Texture;
  case content::AssetTypeTag::Material:
    return Symbol::Material;
  case content::AssetTypeTag::Script:
    return Symbol::Script;
  case content::AssetTypeTag::Scene:
    return Symbol::Scene;
  case content::AssetTypeTag::Animation:
    return Symbol::Keyframe;
  case content::AssetTypeTag::AnimationController:
    return Symbol::State;
  case content::AssetTypeTag::Audio:
    return Symbol::Audio;
  case content::AssetTypeTag::Prefab:
    return Symbol::Prefab;
  case content::AssetTypeTag::Shader:
    return Symbol::Paint;
  case content::AssetTypeTag::Environment:
    return Symbol::World;
  case content::AssetTypeTag::NavMesh:
    return Symbol::Navmesh;
  case content::AssetTypeTag::ParticleSystem:
    return Symbol::Sparkle;
  case content::AssetTypeTag::PostProfile:
    return Symbol::Camera;
  case content::AssetTypeTag::Surface:
    return Symbol::Paint;
  case content::AssetTypeTag::Unknown:
    return Symbol::File;
  }
  return Symbol::File;
}

EntityTypeFacts entity_type_facts(const runtime::World &world,
                                  runtime::Entity entity) noexcept {
  EntityTypeFacts facts{};
  facts.camera = world.has_camera_component(entity);
  runtime::LightComponent light{};
  if (world.get_light_component(entity, &light)) {
    facts.directionalLight = light.type == runtime::LightType::Directional;
    facts.pointLight = light.type == runtime::LightType::Point;
  }
  facts.pointLight = facts.pointLight || world.has_point_light_component(entity);
  facts.spotLight = world.has_spot_light_component(entity);
  facts.mesh = world.get_mesh_component_ptr(entity) != nullptr;
  facts.script = world.get_script_component_ptr(entity) != nullptr;
  return facts;
}

} // namespace engine::editor
