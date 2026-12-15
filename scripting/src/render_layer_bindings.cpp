// Implements the Lua bindings of render layers and shadows declared in
// render_layer_bindings.h. One setter and one getter template serve every
// field, each reading and writing the component through the same-frame
// queue (deferred_mutations.h), so a value set earlier in the frame reads
// back before it commits.

#include "render_layer_bindings.h"

#include "deferred_mutations.h"
#include "entity_handle.h"

extern "C" {
#include "lua.h"
}

#include <cstdint>

#include "engine/math/world_component_types.h"

namespace engine::scripting {

namespace {

/// The largest render-layer mask: every one of the 32 layers.
constexpr lua_Integer kMaxMask = 0xFFFFFFFF;

/// Reads argument `index` as a render-layer mask: an integer (a float
/// with no fraction counts) in [0, 2^32). Anything else is refused.
bool read_value(lua_State *state, int index, std::uint32_t *out) noexcept {
  int isInteger = 0;
  const lua_Integer value = lua_tointegerx(state, index, &isInteger);
  if ((isInteger == 0) || (value < 0) || (value > kMaxMask)) {
    return false;
  }
  *out = static_cast<std::uint32_t>(value);
  return true;
}

/// Reads argument `index` as a boolean; a number or a string is refused
/// rather than read as Lua's truthiness.
bool read_value(lua_State *state, int index, bool *out) noexcept {
  if (lua_isboolean(state, index) == 0) {
    return false;
  }
  *out = lua_toboolean(state, index) != 0;
  return true;
}

void push_value(lua_State *state, std::uint32_t value) noexcept {
  lua_pushinteger(state, static_cast<lua_Integer>(value));
}

void push_value(lua_State *state, bool value) noexcept {
  lua_pushboolean(state, value ? 1 : 0);
}

/// engine.set_<field>(entity, value) for `Field` of `Component`.
template <typename Component, typename Value, Value Component::*Field>
int set_field(lua_State *state) noexcept {
  runtime::Entity entity{};
  Value value{};
  Component component{};
  bool ok = read_entity(state, 1, &entity) && read_value(state, 2, &value) &&
            latest_component(entity, &component);
  if (ok) {
    component.*Field = value;
    ok = apply_or_queue_component(entity, component);
  }
  lua_pushboolean(state, ok ? 1 : 0);
  return 1;
}

/// engine.get_<field>(entity) for `Field` of `Component`.
template <typename Component, typename Value, Value Component::*Field>
int get_field(lua_State *state) noexcept {
  runtime::Entity entity{};
  Component component{};
  if (read_entity(state, 1, &entity) && latest_component(entity, &component)) {
    push_value(state, component.*Field);
  } else {
    lua_pushnil(state);
  }
  return 1;
}

/// Sets `mask` on the light of kind `Light` `entity` has, if it has one;
/// `*found` turns true when it does, and false is returned only when it
/// does and the write is refused.
template <typename Light>
bool set_light_mask(runtime::Entity entity, std::uint32_t mask,
                    bool *found) noexcept {
  Light light{};
  if (!latest_component(entity, &light)) {
    return true;
  }
  *found = true;
  light.cullingMask = mask;
  return apply_or_queue_component(entity, light);
}

/// engine.set_light_culling_mask(entity, mask): every light the entity
/// has, of any kind, takes the mask. False when it has none.
int set_light_culling_mask(lua_State *state) noexcept {
  runtime::Entity entity{};
  std::uint32_t mask = 0U;
  bool found = false;
  const bool ok =
      read_entity(state, 1, &entity) && read_value(state, 2, &mask) &&
      set_light_mask<runtime::LightComponent>(entity, mask, &found) &&
      set_light_mask<runtime::PointLightComponent>(entity, mask, &found) &&
      set_light_mask<runtime::SpotLightComponent>(entity, mask, &found);
  lua_pushboolean(state, (ok && found) ? 1 : 0);
  return 1;
}

/// engine.get_light_culling_mask(entity): the mask of the entity's light,
/// the directional-or-point Light first, then the Point and the Spot
/// Light; nil when it has none.
int get_light_culling_mask(lua_State *state) noexcept {
  runtime::Entity entity{};
  if (!read_entity(state, 1, &entity)) {
    lua_pushnil(state);
    return 1;
  }
  runtime::LightComponent light{};
  runtime::PointLightComponent point{};
  runtime::SpotLightComponent spot{};
  if (latest_component(entity, &light)) {
    push_value(state, light.cullingMask);
  } else if (latest_component(entity, &point)) {
    push_value(state, point.cullingMask);
  } else if (latest_component(entity, &spot)) {
    push_value(state, spot.cullingMask);
  } else {
    lua_pushnil(state);
  }
  return 1;
}

using runtime::CameraComponent;
using runtime::MeshComponent;

/// One binding's engine-table name and function.
struct Binding final {
  const char *name;
  lua_CFunction function;
};

constexpr Binding kBindings[] = {
    {"set_render_layers",
     &set_field<MeshComponent, std::uint32_t, &MeshComponent::layers>},
    {"get_render_layers",
     &get_field<MeshComponent, std::uint32_t, &MeshComponent::layers>},
    {"set_cast_shadows",
     &set_field<MeshComponent, bool, &MeshComponent::castShadows>},
    {"get_cast_shadows",
     &get_field<MeshComponent, bool, &MeshComponent::castShadows>},
    {"set_receive_shadows",
     &set_field<MeshComponent, bool, &MeshComponent::receiveShadows>},
    {"get_receive_shadows",
     &get_field<MeshComponent, bool, &MeshComponent::receiveShadows>},
    {"set_camera_culling_mask",
     &set_field<CameraComponent, std::uint32_t, &CameraComponent::cullingMask>},
    {"get_camera_culling_mask",
     &get_field<CameraComponent, std::uint32_t, &CameraComponent::cullingMask>},
    {"set_light_culling_mask", &set_light_culling_mask},
    {"get_light_culling_mask", &get_light_culling_mask},
};

} // namespace

void register_render_layer_bindings(lua_State *state) noexcept {
  for (const Binding &binding : kBindings) {
    lua_pushcfunction(state, binding.function);
    lua_setfield(state, -2, binding.name);
  }
}

} // namespace engine::scripting
