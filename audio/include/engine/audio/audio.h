// Declares audio types and APIs for the Engine audio system: loaded
// sound handles, mixer buses, 3D one-shot playback and steerable voices
// from a fixed instance pool, the camera-following listener, and streamed
// music.

#pragma once

#include <cstddef>
#include <cstdint>

#include "engine/math/vec3.h"

namespace engine::audio {

/// Every file extension load_sound and play_music decode, lowercase. The
/// build refuses to compile when miniaudio lacks a decoder for one of them
/// (miniaudio_impl.cpp), and the asset type table's Sound row lists exactly
/// these (engine_unit_audio_formats).
inline constexpr const char *kLoadableSoundExtensions[] = {".wav", ".ogg",
                                                           ".mp3", ".flac"};

/// Opaque id of a loaded sound (0 = invalid; generation-encoded).
struct SoundHandle final {
  std::uint32_t id = 0U;

  friend constexpr bool operator==(const SoundHandle &,
                                   const SoundHandle &) = default;
};

inline constexpr SoundHandle kInvalidSound{};

/// Distance within which a positional sound plays at its full volume.
/// The default is a third-person camera's distance from the character it
/// follows: the listener sits at the camera, so a sound emitted at the
/// followed entity's feet is about this far away and must not be
/// attenuated as a distant sound would be. A sound meant to fall away
/// from arm's length passes a smaller value.
inline constexpr float kDefaultMinAudibleDistance = 8.0F;
/// How fast a positional sound falls off past its minimum distance, in
/// the inverse model gain = minDistance / (minDistance + rolloff *
/// (distance - minDistance)). 1 is the physical inverse law.
inline constexpr float kDefaultRolloff = 1.0F;
/// Gain below which a positional one-shot is not started at all: at 1/512
/// of full scale it is inaudible against anything else playing, and the
/// fixed instance pool is better spent on a sound that can be heard.
inline constexpr float kInaudibleGain = 1.0F / 512.0F;

/// Playback settings: volume, pitch, looping and, for a positional
/// sound, its attenuation. Playback calls validate them: volume must be
/// finite and >= 0, pitch finite and > 0, minDistance finite and > 0,
/// rolloff finite and >= 0; invalid params make the call return false
/// with a logged diagnostic.
struct PlayParams final {
  float volume = 1.0F;
  float pitch = 1.0F;
  bool loop = false;
  float minDistance = kDefaultMinAudibleDistance;
  float rolloff = kDefaultRolloff;
};

/// The inverse-model gain a positional sound plays at `distance` from the
/// listener under `params`: 1 inside minDistance, falling off past it.
/// The same model and numbers the mixer is configured with, so a caller
/// can judge a sound's audibility before starting it.
float distance_gain(float distance, const PlayParams &params) noexcept;
/// The inverse of distance_gain: how far from the listener a positional
/// sound under `params` has fallen to `gain`. minDistance for a gain of 1
/// or more; infinity where it never falls that far, as with zero rolloff,
/// a gain of 0 or less, or params distance_gain reads as unattenuated.
float distance_at_gain(float gain, const PlayParams &params) noexcept;

/// Audio start-up choices.
struct AudioConfig final {
  /// Mix into no device at all: a headless run keeps every API answering
  /// as with a device while never opening one.
  bool nullDevice = false;
};

/// Starts the mixer and makes every one-shot voice, against the default
/// device or, as `config` asks, against none. False, logged, when the engine
/// or its device cannot be started; true, changing nothing, while audio runs.
bool initialize_audio(const AudioConfig &config) noexcept;
/// Stops every voice and the music, frees every sound and closes the mixer
/// and its device; nothing while audio does not run.
void shutdown_audio() noexcept;

/// Gives the voices whose sounds have ended back to the pool, which would
/// run dry otherwise. A device mixes on its own thread and needs nothing
/// else pumped. Main thread, once a frame.
void update_audio() noexcept;

/// Stops the whole mix where it is (true) or lets it run on (false). A
/// held mix is silent and no voice or music moves in it, so what starts
/// meanwhile is heard from its beginning once it runs: for a game that does
/// not show yet. Audio starts unheld; nothing while it does not run. Main
/// thread; allocates nothing and waits for no mix in progress.
void set_mix_held(bool held) noexcept;

/// Loads a sound from a VFS path (one of kLoadableSoundExtensions) into
/// memory.
/// Refused with a logged diagnostic naming the path when the file exceeds
/// `audio.max_sound_file_bytes` (checked from file metadata before any of
/// it is read) or its header claims more decoded PCM than
/// `audio.max_decoded_pcm_bytes` (checked before the first frame decodes).
/// The sound is decoded once, here, at its own sample rate; a sound of
/// more than two channels is decoded down to stereo. Loading a path that
/// is already loaded decodes nothing and returns the same handle with one
/// more reference, as Unity shares an AudioClip, so any number of scripts
/// may load the sounds they use; a path too long to key the sound by is
/// refused.
SoundHandle load_sound(const char *virtualPath) noexcept;
// Releases every loaded sound, live one-shot, and the streamed music while
// the device stays up: sounds are run-scoped scene content and must not
// survive EnginePipeline::teardown into a later run.
void unload_all_sounds() noexcept;
/// Returns one reference; the last one stops the sound's playback and frees
/// it, and the handle becomes stale.
void unload_sound(SoundHandle handle) noexcept;

/// Called around a reload's swap with the reloaded sound and its path.
using SoundReloadFn = void (*)(SoundHandle sound, const char *virtualPath,
                               void *context) noexcept;

/// What a reload tells its caller. `beforeSwap` runs once the new file has
/// decoded, while the voices playing the old sound still sound, so a
/// caller can note which of its own were playing and start them again;
/// nothing can fail after it. `afterSwap` runs once the new PCM is in
/// place, where a reload is recorded. Either may be null.
struct SoundReloadHooks final {
  SoundReloadFn beforeSwap = nullptr;
  SoundReloadFn afterSwap = nullptr;
  void *context = nullptr;
};

/// Decodes the sound's file again, as its load did, and swaps the new PCM
/// in under the same handle, so every holder keeps it. Every voice playing
/// the old PCM stops, between the hooks. False, with the sound and its
/// voices as they were and a diagnostic naming the path logged, for a
/// stale handle or a file that no longer decodes. Main thread.
bool reload_sound(SoundHandle handle, const SoundReloadHooks &hooks) noexcept;

/// Loaded sounds one poll_sound_changes call checks.
inline constexpr std::size_t kSoundReloadPollSlots = 16U;

/// Checks the next kSoundReloadPollSlots loaded sounds, resuming where the
/// last call stopped, and reloads each whose file time differs from the
/// one recorded when it last decoded. One file-time read per sound
/// checked, and only loaded sounds count, so every loaded sound is
/// checked within ceil(loaded / kSoundReloadPollSlots) calls. A file that
/// fails to decode keeps the old sound and is tried again at its next
/// change; one that is gone keeps it until one with another time is there.
/// Returns how many reloaded. Main thread; for the editor, whose content
/// changes under it.
std::size_t poll_sound_changes(const SoundReloadHooks &hooks) noexcept;

/// Plays the sound on the SFX bus, so the bus's volume applies, as a new
/// voice from the same pool play_sound_oneshot uses: playing it again while
/// it sounds layers a second voice instead of restarting the first. A
/// looping voice holds its pool slot until stop_sound, stop_all or the
/// sound's unload. False for a stale handle, invalid params or an
/// exhausted pool (logged once).
bool play_sound(SoundHandle handle, const PlayParams &params) noexcept;
/// Stops every voice playing this sound.
void stop_sound(SoundHandle handle) noexcept;
/// Stops everything audible: every pooled voice and the streamed music
/// track.
void stop_all() noexcept;

/// Sets the Master bus volume; identical to set_bus_volume(Master, v) —
/// clamped at 0, non-finite input ignored.
void set_master_volume(float volume) noexcept;

/// Mixer buses one-shot and music playback routes through; Master scales
/// everything (it forwards to the engine volume).
enum class AudioBus : std::uint8_t {
  Master = 0,
  Music = 1,
  Sfx = 2,
};

/// Sets one bus's volume (clamped at 0, non-finite ignored; Master
/// forwards to the engine endpoint).
void set_bus_volume(AudioBus bus, float volume) noexcept;

/// Places the 3D listener; the pipeline follows the active camera each
/// frame (forward need not be normalized). Non-finite vectors are
/// rejected and the previous listener transform is kept.
void set_listener(const math::Vec3 &position, const math::Vec3 &forward,
                  const math::Vec3 &up) noexcept;

/// Fire-and-forget spatialized one-shot at a world position on the given
/// bus. Instances come from a fixed pool of voices made when audio starts
/// and recycled by update_audio, so playing allocates nothing; loop is
/// ignored so a one-shot can never pin a pool slot. False when the handle
/// is stale or the pool is exhausted (logged once).
bool play_sound_at(SoundHandle handle, const math::Vec3 &position,
                   const PlayParams &params,
                   AudioBus bus = AudioBus::Sfx) noexcept;

/// Fire-and-forget 2D one-shot on the given bus (same pool and loop rule
/// as play_sound_at).
bool play_sound_oneshot(SoundHandle handle, const PlayParams &params,
                        AudioBus bus = AudioBus::Sfx) noexcept;

/// Opaque id of one playing voice (0 = none; generation-encoded): the
/// playback play_voice started, until it ends, is stopped, or its sound
/// unloads. A handle to a voice that has gone is stale and every call
/// taking it does nothing.
struct VoiceHandle final {
  std::uint32_t id = 0U;

  friend constexpr bool operator==(const VoiceHandle &,
                                   const VoiceHandle &) = default;
};

inline constexpr VoiceHandle kInvalidVoice{};

/// What play_voice starts: the playback settings (loop included), the bus
/// it mixes into, and, when positional, where in the world it plays.
struct VoiceDesc final {
  PlayParams params{};
  AudioBus bus = AudioBus::Sfx;
  bool positional = false;
  math::Vec3 position = math::Vec3(0.0F, 0.0F, 0.0F);
};

/// Starts one voice of the sound from the pool every playback shares and
/// returns a handle to steer it: an emitter whose position, volume, pitch
/// and pause state change while it plays, as an AudioSource's do. A
/// looping voice plays until stop_voice, stop_sound, stop_all or the
/// sound's unload; any other ends by itself. kInvalidVoice for a stale
/// sound, invalid settings or bus, a non-finite position, or an exhausted
/// pool (logged once). Main thread; allocates nothing.
VoiceHandle play_voice(SoundHandle handle, const VoiceDesc &desc) noexcept;
/// True while the voice is sounding or paused; false once it ended, was
/// stopped, or its sound unloaded.
bool voice_active(VoiceHandle voice) noexcept;
/// Moves the voice to a world position (heard only when it was started
/// positional). False for a stale handle or a non-finite position.
bool set_voice_position(VoiceHandle voice,
                        const math::Vec3 &position) noexcept;
/// Changes the voice's volume (finite, >= 0) and pitch (finite, > 0).
/// False, changing nothing, for a stale handle or an invalid value.
bool set_voice_volume_pitch(VoiceHandle voice, float volume,
                            float pitch) noexcept;
/// Pauses the voice where it is, keeping its pool slot, or resumes it
/// from there. False for a stale handle.
bool set_voice_paused(VoiceHandle voice, bool paused) noexcept;
/// Stops the voice and frees its pool slot; nothing for a stale handle.
void stop_voice(VoiceHandle voice) noexcept;

/// Streams a music file on the Music bus; one track plays at a time and a
/// new call replaces the current track. The virtual path resolves through
/// the VFS to a loose OS file (archive-backed streaming is still pending);
/// volume must be finite and >= 0 or the call fails, and a file larger than
/// `audio.max_music_file_bytes` is refused before the stream opens. That
/// cap is advisory: a file that grows while it streams is not cut off
/// (decision 0021).
bool play_music(const char *virtualPath, float volume, bool loop) noexcept;
/// Stops and releases the streamed music track.
void stop_music() noexcept;

} // namespace engine::audio
