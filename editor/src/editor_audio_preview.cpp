// Implements the editor's Audio Source preview declared in
// editor_audio_preview.h, on one steerable voice of the audio pool.

#include "editor_audio_preview.h"

#include <cstdio>
#include <cstdlib>

#include "editor_session.h"
#include "engine/audio/audio.h"
#include "engine/core/console.h"
#include "engine/core/logging.h"
#include "engine/core/text_parse.h"
#include "engine/runtime/editor_asset_service.h"

namespace engine::editor {

namespace {

struct Preview final {
  runtime::Entity entity{};
  audio::SoundHandle sound{};
  audio::VoiceHandle voice{};
};

Preview g_preview{};

/// Loads the sound `source` names, or logs why not.
audio::SoundHandle load_source_sound(
    const runtime::AudioSourceComponent &source) noexcept {
  char path[260] = {};
  const std::uint64_t assetId = runtime::editor_asset_id(source.soundRef);
  if ((assetId == 0U) ||
      !runtime::editor_asset_display_path(assetId, path, sizeof(path))) {
    core::log_message(core::LogLevel::Warning, "editor",
                      "audio preview: the source's sound names no "
                      "catalogued asset");
    return audio::kInvalidSound;
  }
  const audio::SoundHandle sound = audio::load_sound(path);
  if (sound == audio::kInvalidSound) {
    char message[320] = {};
    std::snprintf(message, sizeof(message),
                  "audio preview: %s did not load (see above)", path);
    core::log_message(core::LogLevel::Warning, "editor", message);
  }
  return sound;
}

constexpr core::ConsoleArg kPreviewArgs[] = {
    {"id", core::ConsoleValueType::Integer, true,
     "The entity's persistent id in the editor's scene", true, 1.0,
     4294967295.0},
    {"play", core::ConsoleValueType::Boolean, false,
     "true (the default) previews its Audio Source; false stops the preview",
     false, 0.0, 0.0},
};

constexpr core::ConsoleCommandSpec kPreviewSpec{
    "audio_preview",
    "Preview an entity's Audio Source in the editor while no run plays, or "
    "stop the preview",
    kPreviewArgs,
    2U,
    core::ConsoleValueType::Boolean,
    "True while the preview sounds",
    false};

void audio_preview_command(const char *const *args, int argCount,
                           void *) noexcept {
  const runtime::World *world = editor_session().world;
  const auto id =
      static_cast<runtime::PersistentId>(std::strtoul(args[1], nullptr, 10));
  const runtime::Entity entity = (world != nullptr)
                                     ? world->find_entity_by_persistent_id(id)
                                     : runtime::kInvalidEntity;
  bool play = true;
  if (argCount > 2) {
    static_cast<void>(core::parse_bool_token(args[2], &play));
  }
  runtime::AudioSourceComponent source{};
  if (!play) {
    stop_audio_preview();
    core::console_return_boolean(false);
  } else if (!world_is_editable()) {
    core::console_fail("audio_preview: a run is playing");
  } else if ((entity == runtime::kInvalidEntity) ||
             !world->get_audio_source(entity, &source)) {
    core::console_fail("audio_preview: no entity with that id has an Audio "
                       "Source");
  } else if (!start_audio_preview(entity, source)) {
    core::console_fail("audio_preview: the sound did not play; the log says "
                       "why");
  } else {
    core::console_return_boolean(true);
  }
}

} // namespace

bool start_audio_preview(runtime::Entity entity,
                         const runtime::AudioSourceComponent &source) noexcept {
  stop_audio_preview();
  const audio::SoundHandle sound = load_source_sound(source);
  if (sound == audio::kInvalidSound) {
    return false;
  }
  audio::VoiceDesc desc{};
  desc.params.volume = source.volume;
  desc.params.pitch = source.pitch;
  desc.params.loop = source.loop;
  desc.bus = static_cast<audio::AudioBus>(source.bus);
  desc.positional = false;
  const audio::VoiceHandle voice = audio::play_voice(sound, desc);
  if (voice == audio::kInvalidVoice) {
    audio::unload_sound(sound);
    core::log_message(core::LogLevel::Warning, "editor",
                      "audio preview: the voice did not start");
    return false;
  }
  g_preview = Preview{entity, sound, voice};
  return true;
}

void stop_audio_preview() noexcept {
  audio::stop_voice(g_preview.voice);
  if (g_preview.sound != audio::kInvalidSound) {
    audio::unload_sound(g_preview.sound);
  }
  g_preview = Preview{};
}

runtime::Entity audio_preview_entity() noexcept {
  if ((g_preview.entity != runtime::kInvalidEntity) &&
      !audio::voice_active(g_preview.voice)) {
    stop_audio_preview();
  }
  return g_preview.entity;
}

void update_audio_preview(runtime::Entity selected, bool editing) noexcept {
  const runtime::Entity playing = audio_preview_entity();
  if ((playing != runtime::kInvalidEntity) &&
      (!editing || (playing != selected))) {
    stop_audio_preview();
  }
}

bool register_audio_preview_command() noexcept {
  return core::console_register(kPreviewSpec, &audio_preview_command, nullptr);
}

} // namespace engine::editor
