// Declares the runtime side of AudioSource components: during play it
// starts each enabled source that plays on start, keeps a spatial source's
// voice at its entity's world position and its volume and pitch at the
// component's, and stops a voice when its source is disabled, removed or
// destroyed, its sound changes, or the World's content is replaced.
// Scripts and agents play, stop, pause and resume a source through
// command(). The voice and the loaded sound are runtime state held here,
// never in the component.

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

  /// Applies `command` to `entity`'s source; false, changing nothing, when
  /// the entity has no AudioSource or every source slot is held. Play
  /// starts the sound from its beginning at the next update(), whatever
  /// playOnStart says, replacing what played; Stop silences it until the
  /// next Play, so playOnStart does not restart it; Pause holds it where
  /// it is, or holds back a start still to come, and Resume continues it;
  /// a Play while paused starts it unpaused. A source that is disabled at
  /// the next update() drops what was asked of it. Main thread; allocates
  /// nothing.
  bool command(const World &world, Entity entity,
               AudioSourceCommand command) noexcept;

  /// Whether `entity`'s source is sounding, or will start at the next
  /// update(), and is not paused.
  bool playing(Entity entity) const noexcept;

  /// Whether `entity`'s source is paused.
  bool paused(Entity entity) const noexcept;

  /// The voice playing `entity`'s source, or kInvalidVoice.
  audio::VoiceHandle voice_of(Entity entity) const noexcept;

  /// Called as `sound` is about to be reloaded, while its voices still
  /// sound: each source with a voice on it, playing or paused, starts again
  /// on the new sound, a playing one at the next update() and a paused one
  /// when it resumes, as Play would start it. Main thread.
  void sound_reloading(audio::SoundHandle sound) noexcept;

private:
  struct Entry final {
    Entity entity{};
    core::AssetRef soundRef{};
    audio::SoundHandle sound{};
    audio::VoiceHandle voice{};
    /// Started (or tried to start) since it was last enabled, so a sound
    /// that ended or failed is not started again every frame.
    bool started = false;
    /// A Play waiting for the next update().
    bool playRequested = false;
    bool paused = false;
    bool used = false;
  };

  Entry *find(Entity entity) noexcept;
  const Entry *find(Entity entity) const noexcept;
  Entry *claim(Entity entity, const core::AssetRef &soundRef) noexcept;
  static void silence(Entry &entry) noexcept;
  void sync_epoch(const World &world) noexcept;
  void release(Entry &entry) noexcept;
  void sync(const World &world, const content::AssetCatalog *catalog,
            Entity entity, const AudioSourceComponent &source) noexcept;
  void start(const World &world, const content::AssetCatalog *catalog,
             Entry &entry, const AudioSourceComponent &source) noexcept;

  Entry m_entries[World::kMaxAudioSourceComponents]{};
  std::uint32_t m_contentEpoch = 0U;
};

/// Makes `sources` the one scripts' and agents' AudioSource commands use;
/// null unbinds. The frame pipeline binds its own while it runs.
void bind_audio_sources(AudioSources *sources) noexcept;
/// The bound AudioSources, or null.
AudioSources *bound_audio_sources() noexcept;

/// Reloads the loaded sounds whose files changed (audio::poll_sound_changes):
/// `sources` restarts what played them, and each reload commits in
/// `catalog` (content::note_asset_reloaded) when the catalog holds the
/// file. Main thread, editor only. Returns how many sounds reloaded.
std::size_t poll_sound_reloads(AudioSources &sources,
                               content::AssetCatalog *catalog) noexcept;

} // namespace engine::runtime
