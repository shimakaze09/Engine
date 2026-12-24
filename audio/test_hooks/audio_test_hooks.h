// The audio module's test hooks: the counter that proves the mixer
// allocates while it is set up and while sounds load, never while they
// play; whether audio runs and on what, what is loaded and playing, the
// volume a bus mixes at, and a way to run the mixer on the null device,
// which has no device thread to.

#pragma once

#include <cstddef>
#include <cstdint>

namespace engine::audio {

// Declared, not included: the functions below are defined in audio.cpp,
// which includes audio.h, so including it here would make the two depend
// on each other.
struct SoundHandle;
enum class AudioBus : std::uint8_t;

/// True between a successful initialize_audio and the shutdown_audio that
/// closes it, whichever device the engine mixes into.
bool audio_is_initialized() noexcept;

/// True while the audio engine mixes into no device.
bool audio_uses_null_device() noexcept;

/// The volume the mixer applies to `bus` now; 1 while audio does not run
/// and for a value that names no bus.
float bus_volume(AudioBus bus) noexcept;

/// Heap allocations the mixer (the miniaudio engine and every sound on it)
/// has made since the process started. Playback, one-shots included, adds
/// none.
std::size_t audio_mixer_allocations() noexcept;

/// Sounds loaded now: distinct paths, each counted once however many
/// references it holds.
std::size_t audio_loaded_sound_count() noexcept;

/// The decoded format of the loaded sound `handle`: its channels, its
/// sample rate in Hz and its length in frames, each written when given.
/// False for a handle that names no loaded sound.
bool audio_sound_format(SoundHandle handle, std::uint32_t *channels,
                        std::uint32_t *sampleRate,
                        std::uint64_t *frames) noexcept;

/// Whether a music track is open.
bool audio_music_active() noexcept;

/// Mixes `frames` frames on the null device, as a device thread would, so
/// sounds advance and finish. Writes the peak absolute sample mixed to
/// `peak`, and the left and right channels' own peaks to `leftPeak` and
/// `rightPeak`, each when given. False when audio is not running on the
/// null device.
bool audio_mix_null_device(std::uint32_t frames, float *peak,
                           float *leftPeak = nullptr,
                           float *rightPeak = nullptr) noexcept;

} // namespace engine::audio
