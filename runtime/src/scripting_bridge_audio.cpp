// Implements the audio half of the scripting bridge (scripting_bridge_audio.h):
// sounds, music and buses on the audio module, and AudioSource commands on
// the bound AudioSources.

#include "scripting_bridge_audio.h"

#include "engine/audio/audio.h"
#include "engine/runtime/audio_sources.h"
#include "engine/runtime/world.h"

namespace engine::runtime {

namespace {

std::uint32_t scripting_load_sound(const char *path) noexcept {
  return audio::load_sound(path).id;
}

void scripting_unload_sound(std::uint32_t soundId) noexcept {
  audio::unload_sound(audio::SoundHandle{soundId});
}

bool scripting_play_sound(std::uint32_t soundId, float volume, float pitch,
                          bool loop) noexcept {
  audio::PlayParams params{};
  params.volume = volume;
  params.pitch = pitch;
  params.loop = loop;
  return audio::play_sound(audio::SoundHandle{soundId}, params);
}

void scripting_stop_sound(std::uint32_t soundId) noexcept {
  audio::stop_sound(audio::SoundHandle{soundId});
}

void scripting_stop_all_sounds() noexcept { audio::stop_all(); }

void scripting_set_master_volume(float volume) noexcept {
  audio::set_master_volume(volume);
}

bool scripting_play_sound_at(std::uint32_t soundId, float x, float y, float z,
                             float volume) noexcept {
  audio::PlayParams params{};
  params.volume = volume;
  return audio::play_sound_at(audio::SoundHandle{soundId},
                              math::Vec3(x, y, z), params,
                              audio::AudioBus::Sfx);
}

void scripting_set_bus_volume(std::uint32_t bus, float volume) noexcept {
  if (bus <= static_cast<std::uint32_t>(audio::AudioBus::Sfx)) {
    audio::set_bus_volume(static_cast<audio::AudioBus>(bus), volume);
  }
}

bool scripting_play_music(const char *path, float volume,
                          bool loop) noexcept {
  return audio::play_music(path, volume, loop);
}

void scripting_stop_music() noexcept { audio::stop_music(); }

bool scripting_command_audio_source(World *world, Entity entity,
                                    AudioSourceCommand command) noexcept {
  AudioSources *sources = bound_audio_sources();
  return (world != nullptr) && (sources != nullptr) &&
         sources->command(*world, entity, command);
}

bool scripting_audio_source_playing(World *world, Entity entity) noexcept {
  const AudioSources *sources = bound_audio_sources();
  return (world != nullptr) && (sources != nullptr) &&
         sources->playing(entity);
}

} // namespace

scripting::AudioServices make_scripting_audio_services() noexcept {
  scripting::AudioServices s{};
  s.load_sound = &scripting_load_sound;
  s.unload_sound = &scripting_unload_sound;
  s.play_sound = &scripting_play_sound;
  s.stop_sound = &scripting_stop_sound;
  s.stop_all_sounds = &scripting_stop_all_sounds;
  s.set_master_volume = &scripting_set_master_volume;
  s.play_sound_at = &scripting_play_sound_at;
  s.set_bus_volume = &scripting_set_bus_volume;
  s.play_music = &scripting_play_music;
  s.stop_music = &scripting_stop_music;
  s.command_audio_source_op = &scripting_command_audio_source;
  s.audio_source_playing_op = &scripting_audio_source_playing;
  return s;
}

} // namespace engine::runtime
