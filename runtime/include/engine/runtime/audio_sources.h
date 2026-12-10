// Declares the runtime side of AudioSource components: during play it
// starts each enabled source that plays on start, keeps a spatial source's
// voice at its entity's world position and its volume and pitch at the
// component's, and stops a voice when its source is disabled, removed or
// destroyed, its sound changes, or the World's content is replaced. The
// voice and the loaded sound are runtime state held here, never in the
// component.

#pragma once

#include <cstddef>
#include <cstdint>

#include "engine/audio/audio.h"
#include "engine/content/asset_catalog.h"
#include "engine/runtime/world.h"

namespace engine::runtime {

/// The voices playing AudioSource components, one entry per source.
class AudioSources final {
public:
  AudioSources() noexcept = default;
  AudioSources(const AudioSources &) = delete;
  AudioSources &operator=(const AudioSources &) = delete;

  /// One frame of play: syncs every source in `world` as the header says,
  /// loading each sound through `catalog` (its AssetRef's catalogued
  /// path) on first use. A sound that names nothing catalogued, or will
  /// not load, is reported once per source and the source stays silent.
  /// Main thread, after the frame's transforms are composed; allocates
  /// nothing.
  void update(const World &world, const content::AssetCatalog *catalog) noexcept;

  /// Stops every voice, releases every sound and forgets every source:
  /// the end of play.
  void clear() noexcept;

  /// The voice playing `entity`'s source, or kInvalidVoice.
  audio::VoiceHandle voice_of(Entity entity) const noexcept;

private:
  struct Entry final {
    Entity entity{};
    core::AssetRef soundRef{};
    audio::SoundHandle sound{};
    audio::VoiceHandle voice{};
    /// Started (or tried to start) since it was last enabled, so a sound
    /// that ended or failed is not started again every frame.
    bool started = false;
    bool used = false;
  };

  Entry *find(Entity entity) noexcept;
  Entry *claim(Entity entity) noexcept;
  void release(Entry &entry) noexcept;
  void sync(const World &world, const content::AssetCatalog *catalog,
            Entity entity, const AudioSourceComponent &source) noexcept;
  void start(const World &world, const content::AssetCatalog *catalog,
             Entry &entry, const AudioSourceComponent &source) noexcept;

  Entry m_entries[World::kMaxAudioSourceComponents]{};
  std::uint32_t m_contentEpoch = 0U;
};

} // namespace engine::runtime
