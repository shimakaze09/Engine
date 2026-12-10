// Implements the audio module's input budgets declared in
// audio_budgets.h: the cvars that bound a sound or music file and a
// sound's decoded PCM, checked before the bytes they bound exist.

#include "audio_budgets.h"

#include <cstdio>

#include "engine/core/cvar.h"
#include "engine/core/diagnostic.h"
#include "engine/core/logging.h"
#include "engine/core/vfs.h"

namespace engine::audio {

void register_budget_cvars() noexcept {
  static_cast<void>(core::cvar_register_int(
      kMaxSoundFileBytesCvar, kDefaultMaxSoundFileBytes,
      "Largest file load_sound accepts (bytes); a larger file is refused "
      "before any of it is read"));
  static_cast<void>(core::cvar_register_int(
      kMaxMusicFileBytesCvar, kDefaultMaxMusicFileBytes,
      "Largest file play_music opens (bytes), checked from its size before "
      "the stream opens; advisory, since a file that grows while it streams "
      "is not cut off"));
  static_cast<void>(core::cvar_register_int(
      kMaxDecodedPcmBytesCvar, kDefaultMaxDecodedPcmBytes,
      "Largest decoded PCM a loaded sound's header may claim (bytes); a "
      "larger sound is refused before decoding"));
}

void log_path_error(const char *virtualPath, const char *reason) noexcept {
  core::log_path_diagnostic(core::LogLevel::Error, core::LogChannel::Audio,
                            virtualPath, reason);
}

std::uint64_t budget_bytes(const char *cvarName, int fallback) noexcept {
  const int budget = core::cvar_get_int(cvarName, fallback);
  return (budget > 0) ? static_cast<std::uint64_t>(budget) : 0U;
}

bool file_within_budget(const char *virtualPath, const char *cvarName,
                        int fallback) noexcept {
  std::uint64_t fileBytes = 0U;
  if (!core::vfs_file_size(virtualPath, &fileBytes)) {
    log_path_error(virtualPath, "sound file not found or unreadable");
    return false;
  }
  const std::uint64_t limit = budget_bytes(cvarName, fallback);
  if (fileBytes > limit) {
    char reason[192] = {};
    std::snprintf(reason, sizeof(reason),
                  "file of %llu bytes exceeds %s (%llu), an advisory cap "
                  "checked before streaming",
                  static_cast<unsigned long long>(fileBytes), cvarName,
                  static_cast<unsigned long long>(limit));
    log_path_error(virtualPath, reason);
    return false;
  }
  return true;
}

bool decoded_pcm_within_budget(ma_decoder &decoder,
                               const char *virtualPath) noexcept {
  ma_uint64 frames = 0U;
  if (ma_decoder_get_length_in_pcm_frames(&decoder, &frames) != MA_SUCCESS) {
    return true;
  }
  const std::uint64_t bytesPerFrame = static_cast<std::uint64_t>(
      ma_get_bytes_per_frame(decoder.outputFormat, decoder.outputChannels));
  const std::uint64_t limit =
      budget_bytes(kMaxDecodedPcmBytesCvar, kDefaultMaxDecodedPcmBytes);
  // The comparison divides rather than multiplies so a header claiming
  // any frame count stays overflow-free.
  if ((bytesPerFrame == 0U) ||
      (static_cast<std::uint64_t>(frames) > (limit / bytesPerFrame))) {
    char reason[224] = {};
    std::snprintf(reason, sizeof(reason),
                  "header claims %llu PCM frames of %llu bytes, exceeding %s "
                  "(%llu)",
                  static_cast<unsigned long long>(frames),
                  static_cast<unsigned long long>(bytesPerFrame),
                  kMaxDecodedPcmBytesCvar,
                  static_cast<unsigned long long>(limit));
    log_path_error(virtualPath, reason);
    return false;
  }
  return true;
}

} // namespace engine::audio
