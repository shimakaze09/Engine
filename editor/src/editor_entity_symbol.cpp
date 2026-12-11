// Implements the entity symbol choice declared in editor_entity_symbol.h.

#include "editor_entity_symbol.h"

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
