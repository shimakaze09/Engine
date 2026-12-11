// The audio operations scripting's audio bindings call: sounds, music,
// volumes and the authored AudioSources of the running World.

#pragma once

#include "engine/scripting/services/service_types.h"

namespace engine::scripting {

/// Audio operations the runtime provides to scripting; null until bound.
struct AudioServices {
  std::uint32_t (*load_sound)(const char *path) noexcept = nullptr;
  void (*unload_sound)(std::uint32_t soundId) noexcept = nullptr;
  bool (*play_sound)(std::uint32_t soundId, float volume, float pitch,
                     bool loop) noexcept = nullptr;
  void (*stop_sound)(std::uint32_t soundId) noexcept = nullptr;
  void (*stop_all_sounds)() noexcept = nullptr;
  void (*set_master_volume)(float volume) noexcept = nullptr;
  bool (*play_sound_at)(std::uint32_t soundId, float x, float y, float z,
                        float volume) noexcept = nullptr;
  void (*set_bus_volume)(std::uint32_t bus, float volume) noexcept = nullptr;
  bool (*play_music)(const char *path, float volume,
                     bool loop) noexcept = nullptr;
  void (*stop_music)() noexcept = nullptr;
  /// Plays, stops, pauses or resumes the entity's authored AudioSource
  /// (runtime::AudioSources::command); false, changing nothing, when it
  /// has none or no run is playing.
  bool (*command_audio_source_op)(runtime::World *world,
                                  runtime::Entity entity,
                                  runtime::AudioSourceCommand command) noexcept =
      nullptr;
  /// Whether the entity's AudioSource is sounding, or starts this frame,
  /// and is not paused.
  bool (*audio_source_playing_op)(runtime::World *world,
                                  runtime::Entity entity) noexcept = nullptr;
};

} // namespace engine::scripting
