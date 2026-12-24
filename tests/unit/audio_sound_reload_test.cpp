// Verifies a loaded sound's hot reload through the production audio
// module: a sound whose file changes decodes again under the same handle,
// its voices stop between the two hooks (the first seeing them still
// sounding), a file that no longer decodes keeps the old sound and its
// voices, an unchanged file decodes nothing, nor does one that is gone or
// came back as it was (#1652), a stale handle is refused, and one poll
// checks at most kSoundReloadPollSlots loaded sounds.

#include "engine/audio/audio.h"
#include "sound_decode_test_hooks.h"

#include <chrono>
#include <cstdint>
#include <cstdio>
#include <filesystem>
#include <system_error>

#include "../test_harness.h"
#include "audio_test_hooks.h"
#include "engine/core/vfs.h"
#include "wav_fixture.h"

namespace {

namespace fs = std::filesystem;
namespace au = engine::audio;

/// What the hooks saw.
struct HookLog final {
  int before = 0;
  int after = 0;
  au::SoundHandle sound{};
  au::VoiceHandle voice{};
  bool voiceSoundingBefore = false;
};

void on_before(au::SoundHandle sound, const char *, void *context) noexcept {
  auto *log = static_cast<HookLog *>(context);
  ++log->before;
  log->sound = sound;
  log->voiceSoundingBefore = au::voice_active(log->voice);
}

void on_after(au::SoundHandle sound, const char *, void *context) noexcept {
  auto *log = static_cast<HookLog *>(context);
  ++log->after;
  log->sound = sound;
}

/// Moves the file's time on, so a poll sees it changed even when the
/// rewrite lands within the file system's time resolution.
void touch_later(const fs::path &path, int seconds) {
  std::error_code ec;
  const auto now = fs::last_write_time(path, ec);
  fs::last_write_time(path, now + std::chrono::seconds(seconds), ec);
}

bool write_bytes(const fs::path &path, const char *text) {
  std::FILE *file = nullptr;
#ifdef _WIN32
  if (fopen_s(&file, path.string().c_str(), "wb") != 0) {
    return false;
  }
#else
  file = std::fopen(path.string().c_str(), "wb");
  if (file == nullptr) {
    return false;
  }
#endif
  const bool ok = std::fputs(text, file) >= 0;
  return (std::fclose(file) == 0) && ok;
}

void check_reload(engine::tests::TestContext &ctx, const fs::path &scratch) {
  const au::SoundHandle sound = au::load_sound("reload/tone.wav");
  std::uint32_t channels = 0U;
  std::uint64_t frames = 0U;
  ctx.check((sound != au::kInvalidSound) &&
                au::audio_sound_format(sound, &channels, nullptr, &frames) &&
                (channels == 1U) && (frames == 220U),
            "the first file loads mono, 220 frames");
  au::VoiceDesc loop{};
  loop.params.loop = true;
  HookLog log{};
  log.voice = au::play_voice(sound, loop);
  ctx.check(au::voice_active(log.voice), "a looping voice plays the sound");
  const au::SoundReloadHooks hooks{&on_before, &on_after, &log};

  const std::size_t decodes = au::audio_decoder_opens();
  ctx.check(au::poll_sound_changes(hooks) == 0U, "an unchanged file stays");
  ctx.check(au::audio_decoder_opens() == decodes,
            "an unchanged file is not decoded again");

  ctx.check(write_wav(scratch / "tone.wav", 330U, 330U * 4U, 100, 2U),
            "rewrite the file as stereo, 330 frames");
  touch_later(scratch / "tone.wav", 2);
  ctx.check(au::poll_sound_changes(hooks) == 1U, "the edited file reloads");
  ctx.check((log.before == 1) && (log.after == 1) && (log.sound == sound),
            "both hooks ran once, with the sound's own handle");
  ctx.check(log.voiceSoundingBefore,
            "the voice still sounded when the first hook ran");
  ctx.check(!au::voice_active(log.voice), "the swap stopped the old voice");
  ctx.check(au::audio_sound_format(sound, &channels, nullptr, &frames) &&
                (channels == 2U) && (frames == 330U),
            "the same handle holds the new decode");
  ctx.check(au::load_sound("reload/tone.wav") == sound,
            "loading the path again shares the reloaded sound");
  au::unload_sound(sound);

  log.voice = au::play_voice(sound, loop);
  ctx.check(write_bytes(scratch / "tone.wav", "not a sound file"),
            "replace the file with bytes that do not decode");
  touch_later(scratch / "tone.wav", 4);
  ctx.check(au::poll_sound_changes(hooks) == 0U, "a broken file reloads nothing");
  ctx.check((log.before == 1) && (log.after == 1),
            "a failed reload runs neither hook");
  ctx.check(au::voice_active(log.voice) &&
                au::audio_sound_format(sound, &channels, nullptr, &frames) &&
                (channels == 2U) && (frames == 330U),
            "a failed reload keeps the sound and its voice");
  const std::size_t decodesAfterFailure = au::audio_decoder_opens();
  ctx.check((au::poll_sound_changes(hooks) == 0U) &&
                (au::audio_decoder_opens() == decodesAfterFailure),
            "the broken file is not retried until it changes again");

  au::unload_sound(sound);
  ctx.check(!au::reload_sound(sound, hooks), "a stale handle is refused");
}

/// EXPECTATION (#1652): a sound whose file was moved away plays on, and is
/// decoded again only once a file with another time is there. On base the
/// missing file counted as an edit, and its decode failed with an error.
void check_gone(engine::tests::TestContext &ctx, const fs::path &scratch) {
  std::error_code ec;
  const fs::path file = scratch / "gone.wav";
  const fs::path away = scratch / "away.wav";
  ctx.check(write_wav(file, 220U, 440U, 100), "write a sound");
  const au::SoundHandle sound = au::load_sound("reload/gone.wav");
  au::VoiceDesc loop{};
  loop.params.loop = true;
  const au::VoiceHandle voice = au::play_voice(sound, loop);
  const std::size_t decodes = au::audio_decoder_opens();
  const au::SoundReloadHooks none{};
  fs::rename(file, away, ec);
  ctx.check(!ec && (au::poll_sound_changes(none) == 0U) &&
                (au::audio_decoder_opens() == decodes) &&
                au::voice_active(voice),
            "a sound whose file is gone plays on and is not decoded");
  fs::rename(away, file, ec);
  ctx.check(!ec && (au::poll_sound_changes(none) == 0U) &&
                (au::audio_decoder_opens() == decodes),
            "nor is it once the same file is back");
  fs::remove(file, ec);
  ctx.check(!ec && (au::poll_sound_changes(none) == 0U) &&
                write_wav(file, 330U, 330U * 4U, 100, 2U),
            "another file takes its place");
  touch_later(file, 2);
  ctx.check(au::poll_sound_changes(none) == 1U, "and that one is loaded");
  au::unload_sound(sound);
}

void check_poll_bound(engine::tests::TestContext &ctx, const fs::path &scratch) {
  constexpr std::size_t kCount = au::kSoundReloadPollSlots + 4U;
  au::SoundHandle sounds[kCount] = {};
  bool loaded = true;
  for (std::size_t i = 0U; i < kCount; ++i) {
    char name[32] = {};
    std::snprintf(name, sizeof(name), "many%02zu.wav", i);
    loaded = loaded && write_wav(scratch / name, 64U, 128U);
    char path[64] = {};
    std::snprintf(path, sizeof(path), "reload/%s", name);
    sounds[i] = au::load_sound(path);
    loaded = loaded && (sounds[i] != au::kInvalidSound);
  }
  ctx.check(loaded, "load one more than two polls' worth of sounds");
  for (std::size_t i = 0U; i < kCount; ++i) {
    char name[32] = {};
    std::snprintf(name, sizeof(name), "many%02zu.wav", i);
    touch_later(scratch / name, 2);
  }
  const au::SoundReloadHooks none{};
  const std::size_t first = au::poll_sound_changes(none);
  const std::size_t second = au::poll_sound_changes(none);
  ctx.check(first == au::kSoundReloadPollSlots,
            "one poll checks at most kSoundReloadPollSlots loaded sounds");
  ctx.check(second == (kCount - au::kSoundReloadPollSlots),
            "the next poll resumes where the last stopped");
  for (const au::SoundHandle sound : sounds) {
    au::unload_sound(sound);
  }
}

} // namespace

int main() {
  engine::tests::TestContext ctx;
  std::error_code ec;
  const fs::path scratch = fs::current_path(ec) / "engine_audio_reload_test";
  fs::remove_all(scratch, ec);
  fs::create_directories(scratch, ec);
  if (ec || !write_wav(scratch / "tone.wav", 220U, 440U, 100) ||
      !engine::core::initialize_vfs() ||
      !engine::core::mount("reload", scratch.string().c_str())) {
    std::fprintf(stderr, "FAIL: fixture setup\n");
    return 1;
  }
  if (!au::initialize_audio(au::AudioConfig{})) {
    ctx.skip("sound reload (no audio device)");
  } else {
    check_reload(ctx, scratch);
    check_gone(ctx, scratch);
    check_poll_bound(ctx, scratch);
    au::shutdown_audio();
  }
  engine::core::shutdown_vfs();
  fs::remove_all(scratch, ec);
  return ctx.finish("audio_sound_reload");
}
