// Declares the audio module's input budgets and its path diagnostic.

#pragma once

#include <cstdint>

#include "miniaudio_include.h"

namespace engine::audio {

// Input budgets, cvar-configurable and enforced before the bytes they
// bound exist in memory: a sound file is read whole and decoded once at
// load, parsing untrusted bytes, so the bytes read are capped by the
// bounded VFS read on the handle it consumes, and the PCM a header claims
// is capped from the decoder's reported length before the first frame
// decodes. Streamed music never sits in memory whole, so it carries only
// a file cap, and that cap is advisory: it is checked from metadata before
// the stream opens, and a file that grows after the check streams on
// (decision 0021).
inline constexpr int kDefaultMaxSoundFileBytes = 32 * 1024 * 1024;
inline constexpr int kDefaultMaxMusicFileBytes = 512 * 1024 * 1024;
inline constexpr int kDefaultMaxDecodedPcmBytes = 256 * 1024 * 1024;
inline constexpr const char *kMaxSoundFileBytesCvar = "audio.max_sound_file_bytes";
inline constexpr const char *kMaxMusicFileBytesCvar = "audio.max_music_file_bytes";
inline constexpr const char *kMaxDecodedPcmBytesCvar = "audio.max_decoded_pcm_bytes";

/// Registers the budget cvars; a later initialize_audio finds them already
/// present, which registration reports as false and is not a failure.
void register_budget_cvars() noexcept;

/// Logs one audio diagnostic in the `<path>: <reason>` shape the editor
/// console parses for its navigation actions.
void log_path_error(const char *virtualPath, const char *reason) noexcept;

/// The byte budget a cvar currently holds; a value below zero bounds
/// nothing meaningful and is treated as zero.
std::uint64_t budget_bytes(const char *cvarName, int fallback) noexcept;

/// Refuses a file larger than the named budget before any of it is read;
/// the size comes from file metadata, so an oversized input costs no
/// allocation. A missing or unreadable file is refused here as well. The
/// streamed-music path uses this: its bytes are read by miniaudio's own
/// file stream, never allocated whole, so metadata is the only bound
/// available before the stream opens.
bool file_within_budget(const char *virtualPath, const char *cvarName,
                        int fallback) noexcept;

/// Refuses a decoder whose header claims more PCM than the budget before
/// the first frame decodes: frames times the decoder's output frame size.
/// A source that cannot report a length passes, since nothing in its
/// header bounds it; the file cap is what limits such inputs.
bool decoded_pcm_within_budget(ma_decoder &decoder,
                               const char *virtualPath) noexcept;

} // namespace engine::audio
