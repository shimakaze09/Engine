// Implements the entity label and the entity and asset type symbol choices
// declared in editor_entity_symbol.h.

#include "editor_entity_symbol.h"

#include <algorithm>
#include <cstdio>
#include <iterator>

namespace engine::editor {

namespace {

/// A kind an entity can be: the fact that makes it one, its symbol and its
/// name.
struct EntityKind final {
  bool EntityTypeFacts::*fact;
  Symbol symbol;
  const char *name;
};

/// The kinds, the first that holds deciding: what an entity is made to be
/// comes before the mesh it is seen by, and a mesh before what plays on it.
constexpr EntityKind kEntityKinds[] = {
    {&EntityTypeFacts::camera, Symbol::Camera, "Camera"},
    {&EntityTypeFacts::directionalLight, Symbol::Sun, "Directional Light"},
    {&EntityTypeFacts::pointLight, Symbol::Bulb, "Point Light"},
    {&EntityTypeFacts::spotLight, Symbol::Spot, "Spot Light"},
    {&EntityTypeFacts::skyLight, Symbol::Sky, "Sky Light"},
    {&EntityTypeFacts::fog, Symbol::Fog, "Fog"},
    {&EntityTypeFacts::reflectionProbe, Symbol::Reflection, "Reflection Probe"},
    {&EntityTypeFacts::sceneCapture, Symbol::Capture, "Scene Capture"},
    {&EntityTypeFacts::postVolume, Symbol::Sliders, "Post Volume"},
    {&EntityTypeFacts::decal, Symbol::Decal, "Decal"},
    {&EntityTypeFacts::navMeshSurface, Symbol::Navmesh, "Nav Mesh Surface"},
    {&EntityTypeFacts::foliagePatch, Symbol::Foliage, "Foliage Patch"},
    {&EntityTypeFacts::meshScatter, Symbol::Scatter, "Mesh Scatter"},
    {&EntityTypeFacts::character, Symbol::Person, "Character"},
    {&EntityTypeFacts::mesh, Symbol::Mesh, "Mesh"},
    {&EntityTypeFacts::particleEmitter, Symbol::Sparkle, "Particle Emitter"},
    {&EntityTypeFacts::audioSource, Symbol::Audio, "Audio Source"},
    {&EntityTypeFacts::script, Symbol::Script, "Script"},
};

/// The kind `facts` make an entity, or null for a plain one.
const EntityKind *entity_kind(const EntityTypeFacts &facts) noexcept {
  const auto *found = std::find_if(
      std::begin(kEntityKinds), std::end(kEntityKinds),
      [&facts](const EntityKind &kind) noexcept { return facts.*(kind.fact); });
  return (found != std::end(kEntityKinds)) ? found : nullptr;
}

} // namespace

void entity_display_label(const runtime::World &world, runtime::Entity entity,
                          char *out, std::size_t size) noexcept {
  if ((out == nullptr) || (size == 0U)) {
    return;
  }
  runtime::NameComponent name{};
  if (world.is_alive(entity) && world.get_name_component(entity, &name) &&
      (name.name[0] != '\0')) {
    std::snprintf(out, size, "%s", name.name);
  } else {
    std::snprintf(out, size, "Entity [%u]", entity.index);
  }
}

Symbol entity_type_symbol(const EntityTypeFacts &facts) noexcept {
  const EntityKind *kind = entity_kind(facts);
  return (kind != nullptr) ? kind->symbol : Symbol::Entity;
}

const char *entity_type_name(const EntityTypeFacts &facts) noexcept {
  const EntityKind *kind = entity_kind(facts);
  return (kind != nullptr) ? kind->name : "Entity";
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
    return Symbol::Sliders;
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
  if (!world.is_alive(entity)) {
    return facts;
  }
  facts.camera = world.has_camera_component(entity);
  runtime::LightComponent light{};
  if (world.get_light_component(entity, &light)) {
    facts.directionalLight = light.type == runtime::LightType::Directional;
    facts.pointLight = light.type == runtime::LightType::Point;
  }
  facts.pointLight = facts.pointLight || world.has_point_light_component(entity);
  facts.spotLight = world.has_spot_light_component(entity);
  runtime::SkyLightComponent sky{};
  facts.skyLight = world.get_sky_light_component(entity, &sky);
  runtime::FogComponent fog{};
  facts.fog = world.get_fog(entity, &fog);
  facts.reflectionProbe = world.has_reflection_probe_component(entity);
  facts.sceneCapture = world.has_scene_capture_component(entity);
  runtime::PostVolumeComponent volume{};
  facts.postVolume = world.get_post_volume(entity, &volume);
  runtime::DecalComponent decal{};
  facts.decal = world.get_decal(entity, &decal);
  facts.navMeshSurface = world.has_nav_mesh_surface(entity);
  facts.foliagePatch = world.has_foliage_patch_component(entity);
  runtime::MeshScatterComponent scatter{};
  facts.meshScatter = world.get_mesh_scatter(entity, &scatter);
  facts.character = world.has_character_controller(entity);
  facts.mesh = world.get_mesh_component_ptr(entity) != nullptr;
  facts.particleEmitter = world.has_particle_emitter(entity);
  facts.audioSource = world.has_audio_source(entity);
  facts.script = world.get_script_component_ptr(entity) != nullptr;
  return facts;
}

} // namespace engine::editor
