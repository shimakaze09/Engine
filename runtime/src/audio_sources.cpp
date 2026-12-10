// Implements the AudioSource runtime declared in audio_sources.h, on the
// audio pool's steerable voices (audio::play_voice).

#include "engine/runtime/audio_sources.h"

#include <cstdio>

#include "engine/core/logging.h"

namespace engine::runtime {

namespace {

/// Reports, once per source, why its sound will not play.
void report_silent(Entity entity, const char *why) noexcept {
  char message[192] = {};
  std::snprintf(message, sizeof(message),
                "audio source on entity %u stays silent: %s",
                static_cast<unsigned>(entity.index), why);
  core::log_message(core::LogLevel::Warning, "audio", message);
}

/// Where a spatial source plays: its entity's composed world position.
math::Vec3 source_position(const World &world, Entity entity) noexcept {
  const WorldTransform *transform = world.get_world_transform_read_ptr(entity);
  return (transform != nullptr) ? transform->position
                                : math::Vec3(0.0F, 0.0F, 0.0F);
}

} // namespace

AudioSources::Entry *AudioSources::find(Entity entity) noexcept {
  for (Entry &entry : m_entries) {
    if (entry.used && (entry.entity == entity)) {
      return &entry;
    }
  }
  return nullptr;
}

AudioSources::Entry *AudioSources::claim(Entity entity) noexcept {
  Entry *entry = find(entity);
  if (entry != nullptr) {
    return entry;
  }
  for (Entry &candidate : m_entries) {
    if (!candidate.used) {
      candidate = Entry{};
      candidate.entity = entity;
      candidate.used = true;
      return &candidate;
    }
  }
  return nullptr;
}

void AudioSources::release(Entry &entry) noexcept {
  audio::stop_voice(entry.voice);
  if (entry.sound != audio::kInvalidSound) {
    audio::unload_sound(entry.sound);
  }
  entry = Entry{};
}

void AudioSources::start(const World &world,
                         const content::AssetCatalog *catalog, Entry &entry,
                         const AudioSourceComponent &source) noexcept {
  entry.started = true;
  if (entry.sound == audio::kInvalidSound) {
    const content::AssetMetadata *metadata =
        (catalog != nullptr)
            ? content::find_asset_metadata_by_ref(catalog, source.soundRef)
            : nullptr;
    if (metadata == nullptr) {
      report_silent(entry.entity, "its sound names no catalogued asset");
      return;
    }
    entry.sound = audio::load_sound(metadata->filePath.data());
    if (entry.sound == audio::kInvalidSound) {
      report_silent(entry.entity, "its sound did not load (see above)");
      return;
    }
  }
  audio::VoiceDesc desc{};
  desc.params.volume = source.volume;
  desc.params.pitch = source.pitch;
  desc.params.loop = source.loop;
  desc.params.minDistance = source.minDistance;
  desc.params.rolloff = source.rolloff;
  desc.bus = static_cast<audio::AudioBus>(source.bus);
  desc.positional = source.spatial;
  desc.position = source_position(world, entry.entity);
  entry.voice = audio::play_voice(entry.sound, desc);
}

void AudioSources::sync(const World &world,
                        const content::AssetCatalog *catalog, Entity entity,
                        const AudioSourceComponent &source) noexcept {
  Entry *entry = claim(entity);
  if (entry == nullptr) {
    return;
  }
  // A changed sound is a different source: what played stops, and the
  // new sound starts as a source would.
  if (!(entry->soundRef == source.soundRef)) {
    release(*entry);
    entry->entity = entity;
    entry->soundRef = source.soundRef;
    entry->used = true;
  }
  if (!source.enabled) {
    audio::stop_voice(entry->voice);
    entry->voice = audio::kInvalidVoice;
    entry->started = false;
    return;
  }
  if (!entry->started && source.playOnStart) {
    start(world, catalog, *entry, source);
  }
  if (audio::voice_active(entry->voice)) {
    static_cast<void>(audio::set_voice_volume_pitch(entry->voice,
                                                    source.volume, source.pitch));
    if (source.spatial) {
      static_cast<void>(audio::set_voice_position(
          entry->voice, source_position(world, entity)));
    }
  }
}

void AudioSources::update(const World &world,
                          const content::AssetCatalog *catalog) noexcept {
  if (world.content_epoch() != m_contentEpoch) {
    clear();
    m_contentEpoch = world.content_epoch();
  }
  // A source whose component or entity went stops with it.
  for (Entry &entry : m_entries) {
    if (entry.used && !world.has_audio_source(entry.entity)) {
      release(entry);
    }
  }
  world.for_each<AudioSourceComponent>(
      [&](Entity entity, const AudioSourceComponent &source) noexcept {
        sync(world, catalog, entity, source);
      });
}

void AudioSources::clear() noexcept {
  for (Entry &entry : m_entries) {
    if (entry.used) {
      release(entry);
    }
  }
}

audio::VoiceHandle AudioSources::voice_of(Entity entity) const noexcept {
  for (const Entry &entry : m_entries) {
    if (entry.used && (entry.entity == entity)) {
      return entry.voice;
    }
  }
  return audio::kInvalidVoice;
}

} // namespace engine::runtime
