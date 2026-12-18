// Implements the effects Lua bindings declared in effects_bindings.h. A
// command reaches the run's Particle Emitters through the bound effects
// services; while a script hot reload's scope is open it is held and
// applied only if the reload commits, as an audio call is.

#include "effects_bindings.h"
#include "script_function.h"

#include "entity_handle.h"
#include "reload_transaction.h"
#include "runtime_binding.h"

#include "lua.h"

#include <cstdint>

#include "engine/core/logging.h"
#include "engine/scripting/services/effects_services.h"

namespace engine::scripting {

namespace {

/// Applies `command` to the Particle Emitter of the entity at argument 1,
/// or holds it for an open reload; pushes whether it was applied or held.
int particle_emitter_command(lua_State *state,
                             runtime::ParticleEmitterCommand command) noexcept {
  runtime::Entity entity{};
  const EffectsServices *services = runtime_binding().effectsServices;
  bool ok = false;
  if (runtime_bound() && read_entity(state, 1, &entity) &&
      (services->command_particle_emitter_op != nullptr)) {
    switch (reload_staging(ReloadEffect::ParticleCommand)) {
    case ReloadStaging::None:
      ok = services->command_particle_emitter_op(
          services->particleEmitters, runtime_binding().world, entity,
          command);
      break;
    case ReloadStaging::Staged:
      reload_hold_particle_command(entity,
                                   static_cast<std::uint8_t>(command));
      ok = true;
      break;
    case ReloadStaging::Refused:
      core::log_message(core::LogLevel::Warning, "scripting",
                        "particle emitter call refused: the hot reload "
                        "holds no more");
      break;
    }
  }
  lua_pushboolean(state, ok ? 1 : 0);
  return 1;
}

// engine.play_particle_emitter(entity) → bool: starts the entity's
// Particle Emitter's emission cycle again at the next fixed step, whatever
// its Play On Start says; false when it has none.
int lua_engine_play_particle_emitter(lua_State *state) noexcept {
  return particle_emitter_command(state, runtime::ParticleEmitterCommand::Play);
}

// engine.stop_particle_emitter(entity) → bool: stops emitting; the living
// particles live out their lives.
int lua_engine_stop_particle_emitter(lua_State *state) noexcept {
  return particle_emitter_command(state, runtime::ParticleEmitterCommand::Stop);
}

// engine.clear_particle_emitter(entity) → bool: removes every living
// particle; emission carries on if it was playing.
int lua_engine_clear_particle_emitter(lua_State *state) noexcept {
  return particle_emitter_command(state,
                                  runtime::ParticleEmitterCommand::Clear);
}

// engine.particle_emitter_count(entity) → integer: the entity's living
// particles as of the last fixed step; 0 when it has no started emitter or
// the argument is not an entity.
int lua_engine_particle_emitter_count(lua_State *state) noexcept {
  runtime::Entity entity{};
  const EffectsServices *services = runtime_binding().effectsServices;
  std::uint32_t count = 0U;
  if (runtime_bound() && read_entity(state, 1, &entity) &&
      (services->particle_emitter_count_op != nullptr)) {
    count = services->particle_emitter_count_op(services->particleEmitters,
                                                entity);
  }
  lua_pushinteger(state, static_cast<lua_Integer>(count));
  return 1;
}

} // namespace

namespace {

/// The engine-table functions this module registers.
constexpr ScriptFunction kEffectsFunctions[] = {
    {"play_particle_emitter", &lua_engine_play_particle_emitter,
     "fun(entity: Entity): boolean"},
    {"stop_particle_emitter", &lua_engine_stop_particle_emitter,
     "fun(entity: Entity): boolean"},
    {"clear_particle_emitter", &lua_engine_clear_particle_emitter,
     "fun(entity: Entity): boolean"},
    {"particle_emitter_count", &lua_engine_particle_emitter_count,
     "fun(entity: Entity): integer"},
};

} // namespace

void register_effects_bindings(lua_State *state) noexcept {
  register_script_functions(state, kEffectsFunctions);
}

} // namespace engine::scripting
