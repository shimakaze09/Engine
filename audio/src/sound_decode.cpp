// Implements the sound decode declared in sound_decode.h: the bounded
// file read, the import settings, and the one decode into PCM.

#include "sound_decode.h"

#include <cstdint>
#include <cstdio>
#include <cstdlib>

#include "audio_budgets.h"
#include "engine/content/import_settings_resolve.h"
#include "engine/core/logging.h"
#include "engine/core/vfs.h"

#if defined(ENGINE_TEST_HOOKS)
#include "sound_decode_test_hooks.h"
#endif

namespace engine::audio {

namespace {

#if defined(ENGINE_TEST_HOOKS)
/// Decoders opened since the process started.
std::size_t g_decoderOpens = 0U;
#endif

/// The import settings that apply to the sound at `virtualPath`: its own
/// ".meta" block, else an enclosing folder's; the defaults when neither
/// has one.
content::AudioImportSettings
sound_import_settings(const char *virtualPath) noexcept {
  char osPath[1024] = {};
  content::ResolvedImportSettings resolved{};
  if (core::vfs_resolve_os_path(virtualPath, osPath, sizeof(osPath)) &&
      content::resolve_import_settings(osPath, &resolved)) {
    return resolved.audio;
  }
  return content::AudioImportSettings{};
}

/// Reads the whole file under the sound file budget. The cap is enforced
/// by the read itself, on the size of the handle it consumes, so a file
/// replaced or grown after a metadata check can never allocate past it.
bool read_sound_file(const char *virtualPath, void **data,
                     std::size_t *size) noexcept {
  const std::uint64_t fileLimit =
      budget_bytes(kMaxSoundFileBytesCvar, kDefaultMaxSoundFileBytes);
  switch (core::vfs_read_binary_bounded(virtualPath, fileLimit, data, size)
              .kind) {
  case core::FailureKind::Ok:
    return true;
  case core::FailureKind::CapacityExhausted: {
    char reason[192] = {};
    std::snprintf(reason, sizeof(reason),
                  "file of %llu bytes exceeds %s (%llu)",
                  static_cast<unsigned long long>(*size),
                  kMaxSoundFileBytesCvar,
                  static_cast<unsigned long long>(fileLimit));
    log_path_error(virtualPath, reason);
    return false;
  }
  case core::FailureKind::NotFound:
    log_path_error(virtualPath, "sound file not found or unreadable");
    return false;
  case core::FailureKind::IoFailed:
  default:
    log_path_error(virtualPath, "failed to read sound file via VFS");
    return false;
  }
}

/// Opens a decoder over `size` encoded bytes at `data`.
ma_result init_decoder(const void *data, std::size_t size,
                       const ma_decoder_config &config,
                       ma_decoder *decoder) noexcept {
#if defined(ENGINE_TEST_HOOKS)
  ++g_decoderOpens;
#endif
  return ma_decoder_init_memory(data, size, &config, decoder);
}

/// Opens a decoder over the file's bytes, resampled and folded to mono as
/// the import settings ask; a source of more than two channels is opened
/// again folded to stereo, since one-shot voices mix one or two.
bool open_decoder(const char *virtualPath, const void *data, std::size_t size,
                  ma_decoder *decoder) noexcept {
  ma_decoder_config config = ma_decoder_config_init_default();
  const content::AudioImportSettings settings =
      sound_import_settings(virtualPath);
  config.sampleRate = settings.sampleRate;
  if (settings.forceMono) {
    config.channels = 1U;
  }
  ma_result result = init_decoder(data, size, config, decoder);
  if ((result == MA_SUCCESS) && (decoder->outputChannels > 2U)) {
    ma_decoder_uninit(decoder);
    config.channels = 2U;
    result = init_decoder(data, size, config, decoder);
  }
  return result == MA_SUCCESS;
}

/// Decodes every frame of an open decoder into newly allocated PCM.
bool read_all_frames(ma_decoder &decoder, DecodedSound *out) noexcept {
  ma_uint64 frames = 0U;
  const ma_uint32 bytesPerFrame =
      ma_get_bytes_per_frame(decoder.outputFormat, decoder.outputChannels);
  void *pcm = nullptr;
  if ((ma_decoder_get_length_in_pcm_frames(&decoder, &frames) == MA_SUCCESS) &&
      (frames > 0U) && (bytesPerFrame > 0U)) {
    pcm = std::malloc(static_cast<std::size_t>(frames) * bytesPerFrame);
  }
  ma_uint64 framesRead = 0U;
  if ((pcm == nullptr) ||
      (ma_decoder_read_pcm_frames(&decoder, pcm, frames, &framesRead) !=
       MA_SUCCESS) ||
      (framesRead == 0U)) {
    std::free(pcm);
    return false;
  }
  out->pcm = pcm;
  out->frames = framesRead;
  out->format = decoder.outputFormat;
  out->channels = decoder.outputChannels;
  out->sampleRate = decoder.outputSampleRate;
  return true;
}

} // namespace

bool decode_sound_file(const char *virtualPath, DecodedSound *out) noexcept {
  void *fileData = nullptr;
  std::size_t fileSize = 0U;
  if ((out == nullptr) || !read_sound_file(virtualPath, &fileData, &fileSize)) {
    return false;
  }
  ma_decoder decoder{};
  if (!open_decoder(virtualPath, fileData, fileSize, &decoder)) {
    core::vfs_free(fileData);
    log_path_error(virtualPath, "failed to decode sound file");
    return false;
  }
  // The header is parsed but no frame is decoded yet: a claimed length
  // beyond the PCM budget is refused here, before any frame decodes.
  if (!decoded_pcm_within_budget(decoder, virtualPath)) {
    ma_decoder_uninit(&decoder);
    core::vfs_free(fileData);
    return false;
  }
  DecodedSound decoded{};
  const bool ok = read_all_frames(decoder, &decoded);
  ma_decoder_uninit(&decoder);
  core::vfs_free(fileData);
  if (!ok) {
    log_path_error(virtualPath, "failed to decode sound file");
    return false;
  }
  *out = decoded;
  return true;
}

#if defined(ENGINE_TEST_HOOKS)
std::size_t audio_decoder_opens() noexcept { return g_decoderOpens; }
#endif

} // namespace engine::audio
