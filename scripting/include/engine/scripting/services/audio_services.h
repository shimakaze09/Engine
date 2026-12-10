// The audio operations scripting's audio bindings call: sounds, music
// and volumes.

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
};

} // namespace engine::scripting
