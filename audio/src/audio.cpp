// Implements audio behavior for the Engine audio system.

#include "engine/audio/audio.h"

#include <atomic>
#include <cmath>
#include <cstddef>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <cstring>

#include "audio_budgets.h"
#include "audio_diagnostics.h"
#include "engine/content/import_settings_resolve.h"
#include "engine/core/cvar.h"
#include "engine/core/logging.h"
#include "engine/core/platform.h"
#include "engine/core/vfs.h"
#include "sound_handle.h"

#include "audio_device_start.h"
#include "miniaudio_include.h"

#include "engine/core/diagnostic.h"
#include "engine/core/thread_affinity.h"

namespace engine::audio {

namespace {

/// A loaded sound: decoded PCM and nothing that plays. Every playback is
/// a pooled voice pointed at these frames, so one sound can sound many
/// times at once, each on its bus. Loaded once per path and shared, as
/// Unity's AudioClip and Godot's AudioStream are: a repeated load_sound
/// of a loaded path takes a reference, and the last unload frees it.
struct SoundEntry final {
  bool active = false;
  std::uint32_t generation = 1U;
  std::uint32_t references = 0U;
  char path[kMaxSoundPathBytes] = {};
  void *pcm = nullptr;
  ma_uint64 pcmFrames = 0U;
  ma_format format = ma_format_unknown;
  ma_uint32 channels = 0U;
  ma_uint32 sampleRate = 0U;
};

constexpr std::size_t kMaxOneShotInstances = 32U;

/// A mixer voice made once, when audio starts, and re-pointed at a sound's
/// decoded PCM on each playback, so playing allocates nothing: a sound
/// made per playback would build a mixer node, a heap allocation per
/// gameplay sound event. A voice mixes a fixed channel count, fixed when
/// it is made, so each slot holds a mono and a stereo voice.
struct OneShotVoice final {
  bool ready = false;
  ma_audio_buffer_ref source{};
  ma_sound sound{};
};

/// One playback slot. sourceSlot lets unload_sound stop a playback whose
/// PCM is going away; the generation, advanced each time the slot is
/// freed, makes a VoiceHandle to an earlier playback stale. A paused
/// voice is not playing but keeps its slot.
struct OneShotInstance final {
  bool active = false;
  bool paused = false;
  std::uint32_t generation = 1U;
  std::size_t sourceSlot = 0U;
  OneShotVoice *playing = nullptr;
  OneShotVoice mono{};
  OneShotVoice stereo{};
};

struct AudioState final {
  bool initialized = false;
  bool nullDevice = false;
  bool busesReady = false;
  ma_engine engine{};
  ma_sound_group musicGroup{};
  ma_sound_group sfxGroup{};
  float busVolumes[3] = {1.0F, 1.0F, 1.0F};
  SoundEntry sounds[kMaxSounds] = {};
  OneShotInstance oneShots[kMaxOneShotInstances] = {};
  bool musicActive = false;
  ma_sound music{};
};

AudioState g_audio{};

/// Decoders opened since the process started; playback must open none.
std::size_t g_decoderOpens = 0U;
/// Heap allocations the mixer made, counted by its allocation callbacks.
/// Atomic because miniaudio may allocate from its device thread.
std::atomic<std::size_t> g_mixerAllocations{0U};

void *counted_malloc(std::size_t size, void * /*userData*/) {
  g_mixerAllocations.fetch_add(1U, std::memory_order_relaxed);
  return std::malloc(size);
}

void *counted_realloc(void *block, std::size_t size, void * /*userData*/) {
  g_mixerAllocations.fetch_add(1U, std::memory_order_relaxed);
  return std::realloc(block, size);
}

void counted_free(void *block, void * /*userData*/) { std::free(block); }
/// The one-shot pool's exhaustion warning, once per episode of loaded
/// sounds: reset when they are all unloaded or audio shuts down.
bool g_oneShotPoolWarned = false;

/// Silent PCM a voice reads while no playback holds it, so it never
/// points at a sound's freed PCM.
constexpr float kSilentFrame[2] = {0.0F, 0.0F};

/// Ends a one-shot's playback and returns its slot to the pool. The voice
/// is detached from the mix before its source is pointed back at
/// silence: detaching waits out a mix in progress, so no mix reads the
/// sound's PCM after this returns and the PCM can be freed.
void reset_one_shot(OneShotInstance &instance) noexcept {
  if (!instance.active) {
    return;
  }
  OneShotVoice &voice = *instance.playing;
  ma_sound_stop(&voice.sound);
  ma_node_detach_output_bus(&voice.sound, 0U);
  const ma_uint32 channels = (&voice == &instance.stereo) ? 2U : 1U;
  ma_audio_buffer_ref_uninit(&voice.source);
  static_cast<void>(ma_audio_buffer_ref_init(ma_format_f32, channels,
                                             kSilentFrame, 1U, &voice.source));
  instance.active = false;
  instance.paused = false;
  instance.generation = next_sound_generation(instance.generation);
  instance.playing = nullptr;
}

/// Makes one pooled voice of `channels` channels over silence, detached
/// from the mix until a playback routes it; false leaves it unusable.
bool make_voice(OneShotVoice &voice, ma_uint32 channels) noexcept {
  if (ma_audio_buffer_ref_init(ma_format_f32, channels, kSilentFrame, 1U,
                               &voice.source) != MA_SUCCESS) {
    return false;
  }
  voice.source.sampleRate = ma_engine_get_sample_rate(&g_audio.engine);
  if (ma_sound_init_from_data_source(&g_audio.engine, &voice.source, 0U,
                                     nullptr, &voice.sound) != MA_SUCCESS) {
    ma_audio_buffer_ref_uninit(&voice.source);
    return false;
  }
  ma_node_detach_output_bus(&voice.sound, 0U);
  voice.ready = true;
  return true;
}

/// Releases a pooled voice at shutdown.
void release_voice(OneShotVoice &voice) noexcept {
  if (!voice.ready) {
    return;
  }
  ma_sound_uninit(&voice.sound);
  ma_audio_buffer_ref_uninit(&voice.source);
  voice = OneShotVoice{};
}

/// True when every component is a finite float; positions and listener
/// vectors cross the public API boundary and a NaN would silently poison
/// the spatializer.
bool finite_vec(const math::Vec3 &v) noexcept {
  return std::isfinite(v.x) && std::isfinite(v.y) && std::isfinite(v.z);
}

/// Validates playback params: volume finite and non-negative, pitch finite
/// and positive (miniaudio requires pitch > 0). Invalid params reject the
/// playback call.
bool valid_play_params(const PlayParams &params) noexcept {
  if (!std::isfinite(params.volume) || (params.volume < 0.0F) ||
      !std::isfinite(params.pitch) || (params.pitch <= 0.0F) ||
      !std::isfinite(params.minDistance) || (params.minDistance <= 0.0F) ||
      !std::isfinite(params.rolloff) || (params.rolloff < 0.0F)) {
    core::log_message(core::LogLevel::Error, "audio",
                      "rejected non-finite/out-of-range play params");
    return false;
  }
  return true;
}

/// Rejects enum values outside the declared buses before any array
/// indexing — AudioBus arrives across the public API boundary and a
/// caller-forged value would otherwise write past busVolumes.
bool bus_valid(AudioBus bus) noexcept {
  return static_cast<std::uint8_t>(bus) <=
         static_cast<std::uint8_t>(AudioBus::Sfx);
}

/// Group routing for a bus; nullptr = the engine endpoint (Master).
ma_sound_group *bus_group(AudioBus bus) noexcept;

/// The mixer node a bus's sounds feed: its group, or the engine endpoint.
ma_node *bus_node(AudioBus bus) noexcept {
  ma_sound_group *group = bus_group(bus);
  return (group != nullptr) ? static_cast<ma_node *>(group)
                            : ma_engine_get_endpoint(&g_audio.engine);
}

ma_sound_group *bus_group(AudioBus bus) noexcept {
  if (!g_audio.busesReady) {
    return nullptr;
  }
  switch (bus) {
  case AudioBus::Music:
    return &g_audio.musicGroup;
  case AudioBus::Sfx:
    return &g_audio.sfxGroup;
  case AudioBus::Master:
    break;
  }
  return nullptr;
}

/// Points a fresh read cursor at the entry's decoded PCM. It allocates
/// nothing: the reference only records where the frames are.
bool init_pcm_source(const SoundEntry &entry,
                     ma_audio_buffer_ref *source) noexcept {
  if (ma_audio_buffer_ref_init(entry.format, entry.channels, entry.pcm,
                               entry.pcmFrames, source) != MA_SUCCESS) {
    return false;
  }
  source->sampleRate = entry.sampleRate;
  return true;
}

/// Releases a loaded entry's sound and PCM (not its slot generation).
void release_sound_pcm(SoundEntry &entry) noexcept {
  std::free(entry.pcm);
  entry.pcm = nullptr;
}

/// The first free slot of the pool, or kMaxOneShotInstances.
std::size_t free_one_shot_slot() noexcept {
  for (std::size_t i = 0U; i < kMaxOneShotInstances; ++i) {
    if (!g_audio.oneShots[i].active) {
      return i;
    }
  }
  return kMaxOneShotInstances;
}

/// Routes a voice to its bus and gives it the playback settings and, when
/// positional, its place and attenuation.
void configure_voice(ma_sound &sound, const VoiceDesc &desc) noexcept {
  const PlayParams &params = desc.params;
  ma_sound_set_spatialization_enabled(&sound,
                                      desc.positional ? MA_TRUE : MA_FALSE);
  ma_node_attach_output_bus(&sound, 0U, bus_node(desc.bus), 0U);
  ma_sound_set_volume(&sound, params.volume);
  ma_sound_set_pitch(&sound, params.pitch);
  ma_sound_set_looping(&sound, params.loop ? MA_TRUE : MA_FALSE);
  if (desc.positional) {
    ma_sound_set_position(&sound, desc.position.x, desc.position.y,
                          desc.position.z);
    // Explicit attenuation: the mixer's own defaults hold full volume
    // only within one metre, which silences everything a third-person
    // camera hears.
    ma_sound_set_attenuation_model(&sound, ma_attenuation_model_inverse);
    ma_sound_set_min_distance(&sound, params.minDistance);
    ma_sound_set_rolloff(&sound, params.rolloff);
  }
}

/// Starts a pooled voice from the entry's decoded PCM, as `desc` says;
/// positional playback spatializes at its position. A looping voice keeps
/// its pool slot until stop_voice, stop_sound, stop_all or the sound's
/// unload ends it. Returns the slot, or kMaxOneShotInstances when nothing
/// started.
std::size_t start_one_shot(SoundEntry *entry, std::size_t sourceSlot,
                           const VoiceDesc &desc) noexcept {
  const PlayParams &params = desc.params;
  if ((entry == nullptr) || (entry->pcm == nullptr) || !bus_valid(desc.bus)) {
    return kMaxOneShotInstances;
  }
  if (!valid_play_params(params) ||
      (desc.positional && !finite_vec(desc.position))) {
    return kMaxOneShotInstances;
  }

  const std::size_t slot = free_one_shot_slot();
  if (slot == kMaxOneShotInstances) {
    if (!g_oneShotPoolWarned) {
      g_oneShotPoolWarned = true;
      core::log_message(core::LogLevel::Warning, "audio",
                        "one-shot pool exhausted; sound dropped");
    }
    return kMaxOneShotInstances;
  }

  // Loading brings every sound to one or two channels; a voice mixes no
  // other count, so anything else is refused rather than misread.
  if ((entry->channels != 1U) && (entry->channels != 2U)) {
    core::log_message(core::LogLevel::Error, "audio",
                      "one-shots play mono or stereo sounds only");
    return kMaxOneShotInstances;
  }
  OneShotInstance &instance = g_audio.oneShots[slot];
  OneShotVoice &voice =
      (entry->channels == 1U) ? instance.mono : instance.stereo;
  if (!voice.ready) {
    core::log_message(core::LogLevel::Error, "audio",
                      "no one-shot voice for this channel count");
    return kMaxOneShotInstances;
  }
  // Re-pointing allocates nothing: the source only records where the
  // frames are, and the voice takes the sound's sample rate by rescaling
  // its resampler, which the mix does on its next block once the recorded
  // pitch no longer matches.
  ma_audio_buffer_ref_uninit(&voice.source);
  if (!init_pcm_source(*entry, &voice.source)) {
    static_cast<void>(ma_audio_buffer_ref_init(
        ma_format_f32, entry->channels, kSilentFrame, 1U, &voice.source));
    core::log_message(core::LogLevel::Error, "audio",
                      "failed to start a one-shot instance");
    return kMaxOneShotInstances;
  }
  voice.sound.engineNode.sampleRate = entry->sampleRate;
  voice.sound.engineNode.oldPitch = -1.0F;
  instance.active = true;
  instance.sourceSlot = sourceSlot;
  instance.playing = &voice;

  configure_voice(voice.sound, desc);
  if (ma_sound_start(&voice.sound) != MA_SUCCESS) {
    reset_one_shot(instance);
    return kMaxOneShotInstances;
  }
  return slot;
}

/// Builds an externally visible handle for a live sound slot.
SoundHandle make_sound_handle(std::size_t slot) noexcept {
  if (slot >= kMaxSounds) {
    return kInvalidSound;
  }

  return SoundHandle{encode_slot_handle(slot, g_audio.sounds[slot].generation)};
}

/// Decodes and validates a sound handle against the current slot generation.
SoundEntry *lookup_sound_entry(SoundHandle handle) noexcept {
  if ((handle == kInvalidSound) || !g_audio.initialized) {
    return nullptr;
  }

  std::size_t slot = 0U;
  std::uint32_t generation = 0U;
  if (!decode_slot_handle(handle.id, kMaxSounds, &slot, &generation)) {
    return nullptr;
  }

  SoundEntry &entry = g_audio.sounds[slot];
  if (!entry.active || (entry.generation != generation)) {
    return nullptr;
  }

  return &entry;
}

/// Clears a slot's resources and advances its generation.
void reset_sound_entry(SoundEntry &entry) noexcept {
  const std::uint32_t generation = next_sound_generation(entry.generation);
  entry = SoundEntry{};
  entry.generation = generation;
}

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

} // namespace

std::size_t audio_decoder_opens() noexcept { return g_decoderOpens; }

bool audio_sound_format(SoundHandle handle, std::uint32_t *channels,
                        std::uint32_t *sampleRate,
                        std::uint64_t *frames) noexcept {
  const SoundEntry *entry = lookup_sound_entry(handle);
  if (entry == nullptr) {
    return false;
  }
  if (channels != nullptr) {
    *channels = entry->channels;
  }
  if (sampleRate != nullptr) {
    *sampleRate = entry->sampleRate;
  }
  if (frames != nullptr) {
    *frames = entry->pcmFrames;
  }
  return true;
}

std::size_t audio_loaded_sound_count() noexcept {
  std::size_t count = 0U;
  for (const SoundEntry &entry : g_audio.sounds) {
    count += entry.active ? 1U : 0U;
  }
  return count;
}

bool audio_music_active() noexcept { return g_audio.musicActive; }

std::size_t audio_mixer_allocations() noexcept {
  return g_mixerAllocations.load(std::memory_order_relaxed);
}

bool audio_mix_null_device(std::uint32_t frames, float *peak, float *leftPeak,
                           float *rightPeak) noexcept {
  if (!g_audio.initialized || !g_audio.nullDevice) {
    return false;
  }
  // Mixed in fixed chunks into fixed storage, so mixing allocates nothing.
  constexpr std::uint32_t kChunkFrames = 256U;
  static float chunk[kChunkFrames * 8U] = {};
  const ma_uint32 channels = ma_engine_get_channels(&g_audio.engine);
  if ((channels == 0U) || (channels > 8U)) {
    return false;
  }
  float loudest = 0.0F;
  float left = 0.0F;
  float right = 0.0F;
  std::uint32_t remaining = frames;
  while (remaining > 0U) {
    const std::uint32_t count =
        (remaining < kChunkFrames) ? remaining : kChunkFrames;
    if (ma_engine_read_pcm_frames(&g_audio.engine, chunk, count, nullptr) !=
        MA_SUCCESS) {
      return false;
    }
    for (std::uint32_t i = 0U; i < (count * channels); ++i) {
      loudest = std::fmax(loudest, std::fabs(chunk[i]));
      if ((i % channels) == 0U) {
        left = std::fmax(left, std::fabs(chunk[i]));
      } else if ((i % channels) == 1U) {
        right = std::fmax(right, std::fabs(chunk[i]));
      }
    }
    remaining -= count;
  }
  if (peak != nullptr) {
    *peak = loudest;
  }
  if (leftPeak != nullptr) {
    *leftPeak = left;
  }
  if (rightPeak != nullptr) {
    *rightPeak = right;
  }
  return true;
}

bool initialize_audio() noexcept { return initialize_audio(AudioConfig{}); }

bool audio_uses_null_device() noexcept {
  return g_audio.initialized && g_audio.nullDevice;
}

bool audio_is_initialized() noexcept { return g_audio.initialized; }

/// Initializes the owning system for audio.
bool initialize_audio(const AudioConfig &audioConfig) noexcept {
  if (g_audio.initialized) {
    return true;
  }
  register_budget_cvars();

  ma_engine_config config = ma_engine_config_init();
  config.noDevice = audioConfig.nullDevice ? MA_TRUE : MA_FALSE;
  config.allocationCallbacks.onMalloc = &counted_malloc;
  config.allocationCallbacks.onRealloc = &counted_realloc;
  config.allocationCallbacks.onFree = &counted_free;
  if (audioConfig.nullDevice) {
    // Without a device the engine has no format to take over, so the mix
    // format is fixed here.
    config.channels = 2U;
    config.sampleRate = 48000U;
  }
  // Where audio waits for the user's first gesture, the device is started
  // by hand below, after the platform has prepared it for that wait.
  const bool awaitsUnlock =
      core::platform_caps().needsAudioUnlock && !audioConfig.nullDevice;
  config.noAutoStart = awaitsUnlock ? MA_TRUE : MA_FALSE;

  const ma_result result = ma_engine_init(&config, &g_audio.engine);
  if (result != MA_SUCCESS) {
    core::log_message(
        core::LogLevel::Error, "audio", "failed to initialize audio engine");
    return false;
  }
  if (awaitsUnlock && !start_device_awaiting_unlock(&g_audio.engine)) {
    core::log_message(core::LogLevel::Error, "audio",
                      "failed to start audio engine");
    ma_engine_uninit(&g_audio.engine);
    return false;
  }

  // Both groups or neither: a partial pair would leak the first group,
  // because shutdown releases them only when busesReady is set.
  const bool musicGroupReady =
      ma_sound_group_init(&g_audio.engine, 0U, nullptr, &g_audio.musicGroup) ==
      MA_SUCCESS;
  const bool sfxGroupReady =
      musicGroupReady &&
      (ma_sound_group_init(&g_audio.engine, 0U, nullptr, &g_audio.sfxGroup) ==
       MA_SUCCESS);
  if (musicGroupReady && !sfxGroupReady) {
    ma_sound_group_uninit(&g_audio.musicGroup);
  }
  g_audio.busesReady = musicGroupReady && sfxGroupReady;
  if (!g_audio.busesReady) {
    core::log_message(core::LogLevel::Warning, "audio",
                      "bus groups unavailable; routing through the engine");
  }
  g_audio.busVolumes[0] = 1.0F;
  g_audio.busVolumes[1] = 1.0F;
  g_audio.busVolumes[2] = 1.0F;

  // Every one-shot voice is made now, so playback never allocates.
  std::size_t voicesMissing = 0U;
  for (auto &instance : g_audio.oneShots) {
    voicesMissing += make_voice(instance.mono, 1U) ? 0U : 1U;
    voicesMissing += make_voice(instance.stereo, 2U) ? 0U : 1U;
  }
  if (voicesMissing > 0U) {
    core::log_message(core::LogLevel::Warning, "audio",
                      "some one-shot voices could not be made; fewer "
                      "one-shots can play at once");
  }

  g_audio.initialized = true;
  g_audio.nullDevice = audioConfig.nullDevice;
  core::log_message(core::LogLevel::Info, "audio",
                    audioConfig.nullDevice ? "audio initialized (no device)"
                                           : "audio initialized");
  return true;
}

/// Shuts down the owning system for audio.
/// Releases run-scoped sound content while the engine/buses stay live.
void unload_all_sounds() noexcept {
  if (!g_audio.initialized) {
    return;
  }

  for (auto &instance : g_audio.oneShots) {
    reset_one_shot(instance);
  }
  stop_music();

  for (auto &entry : g_audio.sounds) {
    if (!entry.active) {
      continue;
    }
    release_sound_pcm(entry);
    reset_sound_entry(entry);
  }
  g_oneShotPoolWarned = false;
}

void shutdown_audio() noexcept {
  if (!g_audio.initialized) {
    return;
  }

  for (auto &instance : g_audio.oneShots) {
    reset_one_shot(instance);
    release_voice(instance.mono);
    release_voice(instance.stereo);
  }
  stop_music();
  if (g_audio.busesReady) {
    ma_sound_group_uninit(&g_audio.musicGroup);
    ma_sound_group_uninit(&g_audio.sfxGroup);
    g_audio.busesReady = false;
  }

  for (auto &entry : g_audio.sounds) {
    if (!entry.active) {
      continue;
    }
    release_sound_pcm(entry);
    reset_sound_entry(entry);
  }
  g_oneShotPoolWarned = false;

  ma_engine_uninit(&g_audio.engine);
  g_audio.engine = ma_engine{};
  g_audio.initialized = false;

  core::log_message(core::LogLevel::Info, "audio", "audio shut down");
}

/// Per-frame audio hook: recycles finished one-shot instances so the
/// pool never leaks slots (device-driven playback needs no other pump).
void update_audio() noexcept {
  ENGINE_ASSERT_MAIN_THREAD();
  if (!g_audio.initialized) {
    return;
  }
  for (auto &instance : g_audio.oneShots) {
    if (instance.active && !instance.paused &&
        (ma_sound_is_playing(&instance.playing->sound) == MA_FALSE)) {
      reset_one_shot(instance);
    }
  }
}

/// Loads the requested resource for sound.
SoundHandle load_sound(const char *virtualPath) noexcept {
  ENGINE_ASSERT_MAIN_THREAD();
  if ((virtualPath == nullptr) || !g_audio.initialized) {
    return kInvalidSound;
  }
  // The path is the sound's key, so one that does not fit is refused
  // rather than cut to a key another path could share.
  if (std::strlen(virtualPath) >= kMaxSoundPathBytes) {
    log_path_error(virtualPath, "sound path is too long");
    return kInvalidSound;
  }

  // A loaded path is shared: its PCM is decoded once, and each load takes
  // a reference the matching unload returns.
  std::size_t slot = kMaxSounds;
  for (std::size_t i = 0U; i < kMaxSounds; ++i) {
    SoundEntry &candidate = g_audio.sounds[i];
    if (candidate.active && (std::strcmp(candidate.path, virtualPath) == 0)) {
      ++candidate.references;
      return make_sound_handle(i);
    }
    if (!candidate.active && (slot == kMaxSounds)) {
      slot = i;
    }
  }

  if (slot == kMaxSounds) {
    core::log_message(core::LogLevel::Error, "audio", "sound registry full");
    return kInvalidSound;
  }

  // The file cap is enforced by the read itself, on the size of the handle
  // it consumes, so a file replaced or grown after a metadata check can
  // never allocate past the budget.
  void *fileData = nullptr;
  std::size_t fileSize = 0U;
  const std::uint64_t fileLimit =
      budget_bytes(kMaxSoundFileBytesCvar, kDefaultMaxSoundFileBytes);
  switch (core::vfs_read_binary_bounded(virtualPath, fileLimit, &fileData,
                                        &fileSize)
              .kind) {
  case core::FailureKind::Ok:
    break;
  case core::FailureKind::CapacityExhausted: {
    char reason[192] = {};
    std::snprintf(reason, sizeof(reason),
                  "file of %llu bytes exceeds %s (%llu)",
                  static_cast<unsigned long long>(fileSize),
                  kMaxSoundFileBytesCvar,
                  static_cast<unsigned long long>(fileLimit));
    log_path_error(virtualPath, reason);
    return kInvalidSound;
  }
  case core::FailureKind::NotFound:
    log_path_error(virtualPath, "sound file not found or unreadable");
    return kInvalidSound;
  case core::FailureKind::IoFailed:
  default:
    log_path_error(virtualPath, "failed to read sound file via VFS");
    return kInvalidSound;
  }

  SoundEntry &entry = g_audio.sounds[slot];
  ma_decoder decoder{};
  ma_decoder_config decoderConfig = ma_decoder_config_init_default();
  // The sound's import settings resample it and fold it to one channel as
  // it decodes, so the PCM held is already what was asked for. They are
  // read once, here: a sound already loaded keeps its decode until it is
  // unloaded.
  const content::AudioImportSettings settings =
      sound_import_settings(virtualPath);
  decoderConfig.sampleRate = settings.sampleRate;
  if (settings.forceMono) {
    decoderConfig.channels = 1U;
  }
  ++g_decoderOpens;
  ma_result res =
      ma_decoder_init_memory(fileData, fileSize, &decoderConfig, &decoder);
  if ((res == MA_SUCCESS) && (decoder.outputChannels > 2U)) {
    // One-shot voices mix one or two channels, so a sound with more is
    // decoded down to stereo, once, here.
    ma_decoder_uninit(&decoder);
    decoderConfig.channels = 2U;
    ++g_decoderOpens;
    res = ma_decoder_init_memory(fileData, fileSize, &decoderConfig, &decoder);
  }
  if (res != MA_SUCCESS) {
    core::vfs_free(fileData);
    log_path_error(virtualPath, "failed to decode sound file");
    return kInvalidSound;
  }

  // The header is parsed but no frame is decoded yet: a claimed length
  // beyond the PCM budget is refused here, before any frame decodes.
  if (!decoded_pcm_within_budget(decoder, virtualPath)) {
    ma_decoder_uninit(&decoder);
    core::vfs_free(fileData);
    return kInvalidSound;
  }

  // Decoded once, here: every playback of this sound, one-shots included,
  // reads these frames and never parses or allocates a decoder again.
  ma_uint64 frames = 0U;
  const ma_uint32 bytesPerFrame =
      ma_get_bytes_per_frame(decoder.outputFormat, decoder.outputChannels);
  void *pcm = nullptr;
  if ((ma_decoder_get_length_in_pcm_frames(&decoder, &frames) == MA_SUCCESS) &&
      (frames > 0U) && (bytesPerFrame > 0U)) {
    pcm = std::malloc(static_cast<std::size_t>(frames) * bytesPerFrame);
  }
  ma_uint64 framesRead = 0U;
  const bool decoded =
      (pcm != nullptr) &&
      (ma_decoder_read_pcm_frames(&decoder, pcm, frames, &framesRead) ==
       MA_SUCCESS) &&
      (framesRead > 0U);
  entry.format = decoder.outputFormat;
  entry.channels = decoder.outputChannels;
  entry.sampleRate = decoder.outputSampleRate;
  ma_decoder_uninit(&decoder);
  core::vfs_free(fileData);
  if (!decoded) {
    std::free(pcm);
    log_path_error(virtualPath, "failed to decode sound file");
    return kInvalidSound;
  }
  entry.pcm = pcm;
  entry.pcmFrames = framesRead;
  std::memcpy(entry.path, virtualPath, std::strlen(virtualPath) + 1U);
  entry.references = 1U;
  entry.active = true;
  return make_sound_handle(slot);
}

void unload_sound(SoundHandle handle) noexcept {
  SoundEntry *entry = lookup_sound_entry(handle);
  if (entry == nullptr) {
    return;
  }
  // Another load of the same path still holds it.
  if (entry->references > 1U) {
    --entry->references;
    return;
  }

  const std::size_t sourceSlot =
      static_cast<std::size_t>(entry - &g_audio.sounds[0]);
  for (auto &instance : g_audio.oneShots) {
    if (instance.active && (instance.sourceSlot == sourceSlot)) {
      reset_one_shot(instance);
    }
  }

  release_sound_pcm(*entry);
  reset_sound_entry(*entry);
}

bool play_sound(SoundHandle handle, const PlayParams &params) noexcept {
  ENGINE_ASSERT_MAIN_THREAD();
  SoundEntry *entry = lookup_sound_entry(handle);
  if (entry == nullptr) {
    return false;
  }
  const std::size_t sourceSlot =
      static_cast<std::size_t>(entry - &g_audio.sounds[0]);
  VoiceDesc desc{};
  desc.params = params;
  return start_one_shot(entry, sourceSlot, desc) != kMaxOneShotInstances;
}

void stop_sound(SoundHandle handle) noexcept {
  SoundEntry *entry = lookup_sound_entry(handle);
  if (entry == nullptr) {
    return;
  }
  const std::size_t sourceSlot =
      static_cast<std::size_t>(entry - &g_audio.sounds[0]);
  for (auto &instance : g_audio.oneShots) {
    if (instance.active && (instance.sourceSlot == sourceSlot)) {
      reset_one_shot(instance);
    }
  }
}

/// Stops everything that can be audible: every pooled voice and the
/// streamed music track.
void stop_all() noexcept {
  if (!g_audio.initialized) {
    return;
  }

  for (auto &instance : g_audio.oneShots) {
    reset_one_shot(instance);
  }
  stop_music();
}

/// Master volume routes through the Master bus so the stored value,
/// clamping, and validation stay consistent with set_bus_volume.
void set_master_volume(float volume) noexcept {
  set_bus_volume(AudioBus::Master, volume);
}

void set_bus_volume(AudioBus bus, float volume) noexcept {
  if (!g_audio.initialized || !bus_valid(bus)) {
    return;
  }
  if (!std::isfinite(volume)) {
    core::log_message(core::LogLevel::Error, "audio",
                      "rejected non-finite bus volume");
    return;
  }
  const float clamped = (volume > 0.0F) ? volume : 0.0F;
  g_audio.busVolumes[static_cast<std::size_t>(bus)] = clamped;
  switch (bus) {
  case AudioBus::Master:
    ma_engine_set_volume(&g_audio.engine, clamped);
    break;
  case AudioBus::Music:
    if (g_audio.busesReady) {
      ma_sound_group_set_volume(&g_audio.musicGroup, clamped);
    }
    break;
  case AudioBus::Sfx:
    if (g_audio.busesReady) {
      ma_sound_group_set_volume(&g_audio.sfxGroup, clamped);
    }
    break;
  }
}

float bus_volume(AudioBus bus) noexcept {
  if (!g_audio.initialized || !bus_valid(bus)) {
    return 1.0F;
  }
  return g_audio.busVolumes[static_cast<std::size_t>(bus)];
}

void set_listener(const math::Vec3 &position, const math::Vec3 &forward,
                  const math::Vec3 &up) noexcept {
  if (!g_audio.initialized) {
    return;
  }
  if (!finite_vec(position) || !finite_vec(forward) || !finite_vec(up)) {
    core::log_message(core::LogLevel::Error, "audio",
                      "rejected non-finite listener transform");
    return;
  }
  ma_engine_listener_set_position(&g_audio.engine, 0U, position.x, position.y,
                                  position.z);
  ma_engine_listener_set_direction(&g_audio.engine, 0U, forward.x, forward.y,
                                   forward.z);
  ma_engine_listener_set_world_up(&g_audio.engine, 0U, up.x, up.y, up.z);
}

float distance_gain(float distance, const PlayParams &params) noexcept {
  if (!std::isfinite(distance) || (distance <= params.minDistance)) {
    return 1.0F;
  }
  if (!std::isfinite(params.minDistance) || (params.minDistance <= 0.0F) ||
      !std::isfinite(params.rolloff) || (params.rolloff < 0.0F)) {
    return 1.0F;
  }
  return params.minDistance /
         (params.minDistance +
          (params.rolloff * (distance - params.minDistance)));
}

bool play_sound_at(SoundHandle handle, const math::Vec3 &position,
                   const PlayParams &params, AudioBus bus) noexcept {
  ENGINE_ASSERT_MAIN_THREAD();
  SoundEntry *entry = lookup_sound_entry(handle);
  if (entry == nullptr) {
    return false;
  }
  // A sound too far to be heard never takes one of the fixed instance
  // slots: the pool is better spent on one that can be.
  if (g_audio.initialized && valid_play_params(params)) {
    const ma_vec3f listener =
        ma_engine_listener_get_position(&g_audio.engine, 0U);
    const math::Vec3 toListener =
        math::sub(position, math::Vec3(listener.x, listener.y, listener.z));
    const float distance = math::length(toListener);
    if ((params.volume * distance_gain(distance, params)) < kInaudibleGain) {
      return false;
    }
  }
  const std::size_t sourceSlot =
      static_cast<std::size_t>(entry - &g_audio.sounds[0]);
  VoiceDesc desc{params, bus, true, position};
  desc.params.loop = false;
  return start_one_shot(entry, sourceSlot, desc) != kMaxOneShotInstances;
}

bool play_sound_oneshot(SoundHandle handle, const PlayParams &params,
                        AudioBus bus) noexcept {
  ENGINE_ASSERT_MAIN_THREAD();
  SoundEntry *entry = lookup_sound_entry(handle);
  if (entry == nullptr) {
    return false;
  }
  const std::size_t sourceSlot =
      static_cast<std::size_t>(entry - &g_audio.sounds[0]);
  VoiceDesc desc{params, bus, false, math::Vec3(0.0F, 0.0F, 0.0F)};
  desc.params.loop = false;
  return start_one_shot(entry, sourceSlot, desc) != kMaxOneShotInstances;
}

namespace {

/// The live playback a voice handle names, or null when it is stale.
OneShotInstance *lookup_voice(VoiceHandle voice) noexcept {
  std::size_t slot = 0U;
  std::uint32_t generation = 0U;
  if (!g_audio.initialized ||
      !decode_slot_handle(voice.id, kMaxOneShotInstances, &slot,
                          &generation)) {
    return nullptr;
  }
  OneShotInstance &instance = g_audio.oneShots[slot];
  return (instance.active && (instance.generation == generation)) ? &instance
                                                                  : nullptr;
}

} // namespace

VoiceHandle play_voice(SoundHandle handle, const VoiceDesc &desc) noexcept {
  ENGINE_ASSERT_MAIN_THREAD();
  SoundEntry *entry = lookup_sound_entry(handle);
  if (entry == nullptr) {
    return kInvalidVoice;
  }
  const std::size_t slot = start_one_shot(
      entry, static_cast<std::size_t>(entry - &g_audio.sounds[0]), desc);
  if (slot == kMaxOneShotInstances) {
    return kInvalidVoice;
  }
  return VoiceHandle{encode_slot_handle(slot, g_audio.oneShots[slot].generation)};
}

bool voice_active(VoiceHandle voice) noexcept {
  const OneShotInstance *instance = lookup_voice(voice);
  return (instance != nullptr) &&
         (instance->paused ||
          (ma_sound_is_playing(&instance->playing->sound) == MA_TRUE));
}

bool set_voice_position(VoiceHandle voice,
                        const math::Vec3 &position) noexcept {
  OneShotInstance *instance = lookup_voice(voice);
  if ((instance == nullptr) || !finite_vec(position)) {
    return false;
  }
  ma_sound_set_position(&instance->playing->sound, position.x, position.y,
                        position.z);
  return true;
}

bool set_voice_volume_pitch(VoiceHandle voice, float volume,
                            float pitch) noexcept {
  OneShotInstance *instance = lookup_voice(voice);
  PlayParams params{};
  params.volume = volume;
  params.pitch = pitch;
  if ((instance == nullptr) || !valid_play_params(params)) {
    return false;
  }
  ma_sound_set_volume(&instance->playing->sound, volume);
  ma_sound_set_pitch(&instance->playing->sound, pitch);
  return true;
}

bool set_voice_paused(VoiceHandle voice, bool paused) noexcept {
  OneShotInstance *instance = lookup_voice(voice);
  if (instance == nullptr) {
    return false;
  }
  if (paused && !instance->paused) {
    // Stopping keeps the voice's cursor, so a resume continues from here.
    ma_sound_stop(&instance->playing->sound);
  } else if (!paused && instance->paused) {
    static_cast<void>(ma_sound_start(&instance->playing->sound));
  }
  instance->paused = paused;
  return true;
}

void stop_voice(VoiceHandle voice) noexcept {
  OneShotInstance *instance = lookup_voice(voice);
  if (instance != nullptr) {
    reset_one_shot(*instance);
  }
}

bool play_music(const char *virtualPath, float volume, bool loop) noexcept {
  ENGINE_ASSERT_MAIN_THREAD();
  if ((virtualPath == nullptr) || !g_audio.initialized) {
    return false;
  }
  if (!std::isfinite(volume) || (volume < 0.0F)) {
    core::log_message(core::LogLevel::Error, "audio",
                      "rejected non-finite/negative music volume");
    return false;
  }

  if (!file_within_budget(virtualPath, kMaxMusicFileBytesCvar,
                          kDefaultMaxMusicFileBytes)) {
    return false;
  }

  char osPath[1024] = {};
  if (!core::vfs_resolve_os_path(virtualPath, osPath, sizeof(osPath))) {
    log_path_error(virtualPath, "music path did not resolve");
    return false;
  }

  stop_music();
  if (ma_sound_init_from_file(&g_audio.engine, osPath,
                              MA_SOUND_FLAG_STREAM, bus_group(AudioBus::Music),
                              nullptr, &g_audio.music) != MA_SUCCESS) {
    log_path_error(virtualPath, "failed to open music stream");
    return false;
  }
  g_audio.musicActive = true;
  ma_sound_set_volume(&g_audio.music, volume);
  ma_sound_set_looping(&g_audio.music, loop ? MA_TRUE : MA_FALSE);
  if (ma_sound_start(&g_audio.music) != MA_SUCCESS) {
    stop_music();
    return false;
  }
  return true;
}

void stop_music() noexcept {
  if (!g_audio.musicActive) {
    return;
  }
  ma_sound_stop(&g_audio.music);
  ma_sound_uninit(&g_audio.music);
  g_audio.music = ma_sound{};
  g_audio.musicActive = false;
}

} // namespace engine::audio
