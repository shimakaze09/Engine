// Implements audio Lua bindings: sound loading and playback, music, bus
// and master volume, and play, stop and pause of authored AudioSources.

#include "audio_bindings.h"
#include "script_function.h"

#include "binding_util.h"
#include "deferred_mutations.h"
#include "entity_handle.h"
#include "lua_state.h"
#include "reload_transaction.h"
#include "runtime_binding.h"

extern "C" {
#include "lauxlib.h"
#include "lua.h"
#include "lualib.h"
}

#include <cstdint>
#include <cstddef>
#include <cstdio>
#include <cstring>
#include <limits>

#include "engine/core/logging.h"
#include "engine/core/string_util.h"
#include "engine/math/quat.h"
#include "engine/math/vec3.h"
#include "engine/scripting/services/audio_services.h"

namespace engine::scripting {

namespace {

// engine.load_sound(path) → sound id, 0 on failure. A path already loaded
// returns the same id and takes one more reference, so every instance of
// a script may load the sounds it uses; engine.unload_sound returns one,
// and the last frees the sound. Every sound goes when the play session
// ends.
int lua_engine_load_sound(lua_State *state) noexcept {
  if (!lua_isstring(state, 1)) {
    lua_pushinteger(state, 0);
    return 1;
  }
  const char *path = lua_tostring(state, 1);
  if ((path == nullptr) || !script_path_in_jail(path, "load_sound")) {
    lua_pushinteger(state, 0);
    return 1;
  }
  if ((runtime_binding().services == nullptr) || (runtime_binding().audioServices->load_sound == nullptr)) {
    lua_pushinteger(state, 0);
    return 1;
  }
  lua_pushinteger(state,
                  static_cast<lua_Integer>(runtime_binding().audioServices->load_sound(path)));
  return 1;
}

/// Hands a fire-and-forget audio call to the reload scope when one is
/// open. True when the caller performs the call itself; false when it was
/// held or refused (a refused call is logged and does nothing).
bool audio_call_runs_now(const StagedAudioOp &staged) noexcept {
  switch (reload_staging(ReloadEffect::Audio)) {
  case ReloadStaging::None:
    return true;
  case ReloadStaging::Staged:
    reload_hold_audio(staged);
    return false;
  case ReloadStaging::Refused:
    core::log_message(core::LogLevel::Warning, "scripting",
                      "audio call refused: the hot reload holds no more");
    return false;
  }
  return false;
}

/// Same for a call that reports success: true when the call ran or was
/// held, false when the scope refused it or the call itself failed.
template <typename Call>
bool audio_call_ok(const StagedAudioOp &staged, Call call) noexcept {
  switch (reload_staging(ReloadEffect::Audio)) {
  case ReloadStaging::None:
    return call();
  case ReloadStaging::Staged:
    reload_hold_audio(staged);
    return true;
  case ReloadStaging::Refused:
    core::log_message(core::LogLevel::Warning, "scripting",
                      "audio call refused: the hot reload holds no more");
    return false;
  }
  return false;
}

int lua_engine_unload_sound(lua_State *state) noexcept {
  if (!lua_isnumber(state, 1)) {
    return 0;
  }
  if ((runtime_binding().services != nullptr) && (runtime_binding().audioServices->unload_sound != nullptr)) {
    const auto id = static_cast<std::uint32_t>(lua_tointeger(state, 1));
    StagedAudioOp staged{};
    staged.kind = StagedAudioOp::Kind::UnloadSound;
    staged.id = id;
    if (audio_call_runs_now(staged)) {
      runtime_binding().audioServices->unload_sound(id);
    }
  }
  return 0;
}

// engine.play_sound(sound [, volume, pitch, loop]) → bool. A new voice on
// the SFX bus, so engine.set_bus_volume("sfx", …) applies, and a second
// play layers rather than restarting the first; a loop sounds until
// engine.stop_sound(sound), which stops every voice of the sound.
int lua_engine_play_sound(lua_State *state) noexcept {
  if ((runtime_binding().services == nullptr) || (runtime_binding().audioServices->play_sound == nullptr)) {
    lua_pushboolean(state, 0);
    return 1;
  }
  if (!lua_isnumber(state, 1)) {
    lua_pushboolean(state, 0);
    return 1;
  }
  const auto id = static_cast<std::uint32_t>(lua_tointeger(state, 1));
  float volume = 1.0F;
  float pitch = 1.0F;
  bool loop = false;
  if (!read_optional_finite_number_arg(state, 2, 1.0F, &volume) ||
      !read_optional_finite_number_arg(state, 3, 1.0F, &pitch)) {
    lua_pushboolean(state, 0);
    return 1;
  }
  if (lua_gettop(state) >= 4) {
    loop = lua_toboolean(state, 4) != 0;
  }
  StagedAudioOp staged{};
  staged.kind = StagedAudioOp::Kind::PlaySound;
  staged.id = id;
  staged.a = volume;
  staged.b = pitch;
  staged.flag = loop;
  const bool ok = audio_call_ok(staged, [&]() noexcept {
    return runtime_binding().audioServices->play_sound(id, volume, pitch, loop);
  });
  lua_pushboolean(state, ok ? 1 : 0);
  return 1;
}

int lua_engine_stop_sound(lua_State *state) noexcept {
  if (!lua_isnumber(state, 1)) {
    return 0;
  }
  if ((runtime_binding().services != nullptr) && (runtime_binding().audioServices->stop_sound != nullptr)) {
    const auto id = static_cast<std::uint32_t>(lua_tointeger(state, 1));
    StagedAudioOp staged{};
    staged.kind = StagedAudioOp::Kind::StopSound;
    staged.id = id;
    if (audio_call_runs_now(staged)) {
      runtime_binding().audioServices->stop_sound(id);
    }
  }
  return 0;
}

// engine.play_sound_at(sound, x, y, z [, volume]) → bool
// Spatialized fire-and-forget one-shot on the sfx bus.
int lua_engine_play_sound_at(lua_State *state) noexcept {
  math::Vec3 position{};
  float volume = 1.0F;
  int arg = 2;
  if (!lua_isnumber(state, 1) || !read_vec3_arg(state, &arg, &position) ||
      !read_optional_finite_number_arg(state, arg, 1.0F, &volume)) {
    lua_pushboolean(state, 0);
    return 1;
  }
  bool ok = false;
  if ((runtime_binding().services != nullptr) &&
      (runtime_binding().audioServices->play_sound_at != nullptr)) {
    const auto soundId = static_cast<std::uint32_t>(lua_tointeger(state, 1));
    StagedAudioOp staged{};
    staged.kind = StagedAudioOp::Kind::PlaySoundAt;
    staged.id = soundId;
    staged.a = position.x;
    staged.b = position.y;
    staged.c = position.z;
    staged.d = volume;
    ok = audio_call_ok(staged, [&]() noexcept {
      return runtime_binding().audioServices->play_sound_at(
          soundId, position.x, position.y, position.z, volume);
    });
  }
  lua_pushboolean(state, ok ? 1 : 0);
  return 1;
}

// engine.set_bus_volume(bus, volume): bus is "master", "music", or "sfx".
int lua_engine_set_bus_volume(lua_State *state) noexcept {
  float volume = 0.0F;
  if (!lua_isstring(state, 1) || !read_finite_number_arg(state, 2, &volume)) {
    return 0;
  }
  const char *busName = lua_tostring(state, 1);
  std::uint32_t bus = 0U;
  if (std::strcmp(busName, "music") == 0) {
    bus = 1U;
  } else if (std::strcmp(busName, "sfx") == 0) {
    bus = 2U;
  } else if (std::strcmp(busName, "master") != 0) {
    return 0;
  }
  if ((runtime_binding().services != nullptr) &&
      (runtime_binding().audioServices->set_bus_volume != nullptr)) {
    StagedAudioOp staged{};
    staged.kind = StagedAudioOp::Kind::SetBusVolume;
    staged.id = bus;
    staged.a = volume;
    if (audio_call_runs_now(staged)) {
      runtime_binding().audioServices->set_bus_volume(bus, volume);
    }
  }
  return 0;
}

// engine.play_music(path [, volume, loop]) → bool (streams on the music bus).
int lua_engine_play_music(lua_State *state) noexcept {
  if (!lua_isstring(state, 1)) {
    lua_pushboolean(state, 0);
    return 1;
  }
  const char *path = lua_tostring(state, 1);
  if ((path == nullptr) || !script_path_in_jail(path, "play_music")) {
    lua_pushboolean(state, 0);
    return 1;
  }
  float volume = 1.0F;
  if (!read_optional_finite_number_arg(state, 2, 1.0F, &volume)) {
    lua_pushboolean(state, 0);
    return 1;
  }
  bool ok = false;
  if ((runtime_binding().services != nullptr) &&
      (runtime_binding().audioServices->play_music != nullptr)) {
    const bool loop = (lua_isboolean(state, 3) == 0) ||
                      (lua_toboolean(state, 3) != 0);
    StagedAudioOp staged{};
    staged.kind = StagedAudioOp::Kind::PlayMusic;
    staged.a = volume;
    staged.flag = loop;
    // The jail already bounded the path; a longer one is refused under
    // reload rather than replayed truncated.
    if (reload_transaction_open() &&
        (std::strlen(path) > StagedAudioOp::kMaxPathLength)) {
      ok = false;
    } else {
      std::snprintf(staged.path, sizeof(staged.path), "%s", path);
      ok = audio_call_ok(staged, [&]() noexcept {
        return runtime_binding().audioServices->play_music(path, volume, loop);
      });
    }
  }
  lua_pushboolean(state, ok ? 1 : 0);
  return 1;
}

// engine.stop_music() stops the streamed track.
int lua_engine_stop_music(lua_State *state) noexcept {
  static_cast<void>(state);
  if ((runtime_binding().services != nullptr) &&
      (runtime_binding().audioServices->stop_music != nullptr)) {
    StagedAudioOp staged{};
    staged.kind = StagedAudioOp::Kind::StopMusic;
    if (audio_call_runs_now(staged)) {
      runtime_binding().audioServices->stop_music();
    }
  }
  return 0;
}

/// Asks the bound run to apply `command` to the entity at argument 1's
/// AudioSource, held like any audio call while a hot reload's scope is
/// open; pushes whether it was applied or held.
int audio_source_command(lua_State *state,
                         runtime::AudioSourceCommand command) noexcept {
  runtime::Entity entity{};
  bool ok = false;
  if (read_entity(state, 1, &entity) &&
      (runtime_binding().services != nullptr) &&
      (runtime_binding().audioServices->command_audio_source_op != nullptr)) {
    StagedAudioOp staged{};
    staged.kind = StagedAudioOp::Kind::SourceCommand;
    staged.id = static_cast<std::uint32_t>(command);
    staged.entity = entity;
    ok = audio_call_ok(staged, [&]() noexcept {
      return runtime_binding().audioServices->command_audio_source_op(
          runtime_binding().world, entity, command);
    });
  }
  lua_pushboolean(state, ok ? 1 : 0);
  return 1;
}

// engine.play_audio_source(entity) → bool: plays the entity's authored
// AudioSource from the beginning this frame, whatever its play-on-start
// says; false when it has none.
int lua_engine_play_audio_source(lua_State *state) noexcept {
  return audio_source_command(state, runtime::AudioSourceCommand::Play);
}

// engine.stop_audio_source(entity) → bool: silences it until the next
// play_audio_source.
int lua_engine_stop_audio_source(lua_State *state) noexcept {
  return audio_source_command(state, runtime::AudioSourceCommand::Stop);
}

// engine.pause_audio_source(entity [, paused]) → bool: holds it where it
// is, or with paused false continues it.
int lua_engine_pause_audio_source(lua_State *state) noexcept {
  const bool pause =
      (lua_isboolean(state, 2) == 0) || (lua_toboolean(state, 2) != 0);
  return audio_source_command(state, pause
                                         ? runtime::AudioSourceCommand::Pause
                                         : runtime::AudioSourceCommand::Resume);
}

// engine.is_audio_source_playing(entity) → bool: sounding, or starting
// this frame, and not paused.
int lua_engine_is_audio_source_playing(lua_State *state) noexcept {
  runtime::Entity entity{};
  const bool playing =
      read_entity(state, 1, &entity) &&
      (runtime_binding().services != nullptr) &&
      (runtime_binding().audioServices->audio_source_playing_op != nullptr) &&
      runtime_binding().audioServices->audio_source_playing_op(
          runtime_binding().world, entity);
  lua_pushboolean(state, playing ? 1 : 0);
  return 1;
}

} // namespace

/// Registers this module's engine-table bindings; expects the table at the
/// top of the Lua stack.
namespace {

/// The engine-table functions this module registers.
constexpr ScriptFunction kAudioFunctions[] = {
    {"load_sound", &lua_engine_load_sound, "fun(path: string): integer"},
    {"unload_sound", &lua_engine_unload_sound, "fun(sound: integer)"},
    {"play_sound", &lua_engine_play_sound,
     "fun(sound: integer, volume?: number, pitch?: number, loop?: boolean): "
     "boolean"},
    {"stop_sound", &lua_engine_stop_sound, "fun(sound: integer)"},
    {"play_sound_at", &lua_engine_play_sound_at,
     "fun(sound: integer, x: number|vec3, y?: number, z?: number, volume?: "
     "number): boolean"},
    {"set_bus_volume", &lua_engine_set_bus_volume,
     "fun(bus: string, volume: number)"},
    {"play_music", &lua_engine_play_music,
     "fun(path: string, volume?: number, loop?: boolean): boolean"},
    {"stop_music", &lua_engine_stop_music, "fun()"},
    {"play_audio_source", &lua_engine_play_audio_source,
     "fun(entity: Entity): boolean"},
    {"stop_audio_source", &lua_engine_stop_audio_source,
     "fun(entity: Entity): boolean"},
    {"pause_audio_source", &lua_engine_pause_audio_source,
     "fun(entity: Entity, pause?: boolean): boolean"},
    {"is_audio_source_playing", &lua_engine_is_audio_source_playing,
     "fun(entity: Entity): boolean"},
};

} // namespace

void register_audio_bindings(lua_State *state) noexcept {
  register_script_functions(state, kAudioFunctions);
}

} // namespace engine::scripting
