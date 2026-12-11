// Implements the AudioSource runtime declared in audio_sources.h, on the
// audio pool's steerable voices (audio::play_voice).

#include "engine/runtime/audio_sources.h"

#include <cstdio>
#include <utility>

#include "engine/core/logging.h"

namespace engine::runtime {

namespace {

AudioSources *g_bound = nullptr;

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

const AudioSources::Entry *AudioSources::find(Entity entity) const noexcept {
  for (const Entry &entry : m_entries) {
    if (entry.used && (entry.entity == entity)) {
      return &entry;
    }
  }
  return nullptr;
}

AudioSources::Entry *AudioSources::find(Entity entity) noexcept {
  return const_cast<Entry *>(std::as_const(*this).find(entity));
}

AudioSources::Entry *AudioSources::claim(Entity entity,
                                         const core::AssetRef &soundRef) noexcept {
  Entry *entry = find(entity);
  if (entry != nullptr) {
    return entry;
  }
  for (Entry &candidate : m_entries) {
    if (!candidate.used) {
      candidate = Entry{};
      candidate.entity = entity;
      candidate.soundRef = soundRef;
      candidate.used = true;
      return &candidate;
    }
  }
  return nullptr;
}

void AudioSources::silence(Entry &entry) noexcept {
  audio::stop_voice(entry.voice);
  entry.voice = audio::kInvalidVoice;
  if (entry.sound != audio::kInvalidSound) {
    audio::unload_sound(entry.sound);
    entry.sound = audio::kInvalidSound;
  }
}

void AudioSources::release(Entry &entry) noexcept {
  silence(entry);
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
  Entry *entry = claim(entity, source.soundRef);
  if (entry == nullptr) {
    return;
  }
  // A changed sound is a different source: what played stops, and the
  // new sound starts as a source would, or as a waiting Play asks.
  if (!(entry->soundRef == source.soundRef)) {
    silence(*entry);
    entry->soundRef = source.soundRef;
    entry->started = false;
  }
  if (!source.enabled) {
    audio::stop_voice(entry->voice);
    entry->voice = audio::kInvalidVoice;
    entry->started = false;
    entry->playRequested = false;
    entry->paused = false;
    return;
  }
  // A paused source starts nothing until it resumes: a voice started
  // paused would sound for the mixer's first block anyway.
  if (entry->paused) {
  } else if (entry->playRequested) {
    entry->playRequested = false;
    audio::stop_voice(entry->voice);
    start(world, catalog, *entry, source);
  } else if (!entry->started && source.playOnStart) {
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

void AudioSources::sync_epoch(const World &world) noexcept {
  if (world.content_epoch() != m_contentEpoch) {
    clear();
    m_contentEpoch = world.content_epoch();
  }
}

void AudioSources::update(const World &world,
                          const content::AssetCatalog *catalog) noexcept {
  sync_epoch(world);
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

bool AudioSources::command(const World &world, Entity entity,
                           AudioSourceCommand command) noexcept {
  // A command on a World whose content was just replaced belongs to the
  // new content, so the old entries go first rather than taking it with
  // them at the next update.
  sync_epoch(world);
  AudioSourceComponent source{};
  Entry *entry = world.get_audio_source(entity, &source)
                     ? claim(entity, source.soundRef)
                     : nullptr;
  if (entry == nullptr) {
    return false;
  }
  switch (command) {
  case AudioSourceCommand::Play:
    entry->playRequested = true;
    entry->paused = false;
    return true;
  case AudioSourceCommand::Stop:
    audio::stop_voice(entry->voice);
    entry->voice = audio::kInvalidVoice;
    entry->started = true;
    entry->playRequested = false;
    entry->paused = false;
    return true;
  case AudioSourceCommand::Pause:
  case AudioSourceCommand::Resume:
    entry->paused = (command == AudioSourceCommand::Pause);
    static_cast<void>(audio::set_voice_paused(entry->voice, entry->paused));
    return true;
  }
  return false;
}

bool AudioSources::playing(Entity entity) const noexcept {
  const Entry *entry = find(entity);
  return (entry != nullptr) && !entry->paused &&
         (entry->playRequested || audio::voice_active(entry->voice));
}

bool AudioSources::paused(Entity entity) const noexcept {
  const Entry *entry = find(entity);
  return (entry != nullptr) && entry->paused;
}

audio::VoiceHandle AudioSources::voice_of(Entity entity) const noexcept {
  const Entry *entry = find(entity);
  return (entry != nullptr) ? entry->voice : audio::kInvalidVoice;
}

void AudioSources::sound_reloading(audio::SoundHandle sound) noexcept {
  for (Entry &entry : m_entries) {
    if (entry.used && (entry.sound == sound) &&
        audio::voice_active(entry.voice)) {
      // The swap stops the voice; Play's path starts it on the new sound.
      entry.voice = audio::kInvalidVoice;
      entry.playRequested = true;
    }
  }
}

void bind_audio_sources(AudioSources *sources) noexcept { g_bound = sources; }

AudioSources *bound_audio_sources() noexcept { return g_bound; }

namespace {

/// What a sound reload reaches: the sources to restart, the catalog to
/// record it in.
struct SoundReloadTarget final {
  AudioSources *sources;
  content::AssetCatalog *catalog;
};

void before_sound_swap(audio::SoundHandle sound, const char *,
                       void *context) noexcept {
  static_cast<SoundReloadTarget *>(context)->sources->sound_reloading(sound);
}

void after_sound_swap(audio::SoundHandle, const char *virtualPath,
                      void *context) noexcept {
  content::AssetCatalog *catalog =
      static_cast<SoundReloadTarget *>(context)->catalog;
  const content::AssetMetadata *metadata =
      (catalog != nullptr)
          ? content::find_asset_metadata_by_path(catalog, virtualPath)
          : nullptr;
  if (metadata != nullptr) {
    static_cast<void>(content::note_asset_reloaded(catalog, metadata->assetId));
  }
}

} // namespace

std::size_t poll_sound_reloads(AudioSources &sources,
                               content::AssetCatalog *catalog) noexcept {
  SoundReloadTarget target{&sources, catalog};
  return audio::poll_sound_changes(
      audio::SoundReloadHooks{&before_sound_swap, &after_sound_swap, &target});
}

} // namespace engine::runtime
