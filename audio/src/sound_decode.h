// Declares the one decode every loaded sound goes through: the file read
// under its byte budget, then decoded once, by the sound's import
// settings, to at most two channels under the PCM budget. load_sound and
// a reload share it, so a reloaded sound decodes exactly as its first
// load did.

#pragma once

#include <cstddef>

#include "miniaudio_include.h"

namespace engine::audio {

/// A sound's decoded PCM. `pcm` is std::malloc'd; whoever takes it frees
/// it with std::free.
struct DecodedSound final {
  void *pcm = nullptr;
  ma_uint64 frames = 0U;
  ma_format format = ma_format_unknown;
  ma_uint32 channels = 0U;
  ma_uint32 sampleRate = 0U;
};

/// Reads and decodes the sound at `virtualPath` into `out`. False, with
/// `out` untouched and a diagnostic naming the path logged, when the file
/// is missing, unreadable, over audio.max_sound_file_bytes, undecodable,
/// or claims more PCM than audio.max_decoded_pcm_bytes. Main thread.
bool decode_sound_file(const char *virtualPath, DecodedSound *out) noexcept;

/// How many decoders decode_sound_file has opened since the process
/// started: a sound decodes once per load or reload, so a test can see a
/// shared load decode nothing.
std::size_t decoder_open_count() noexcept;

} // namespace engine::audio
