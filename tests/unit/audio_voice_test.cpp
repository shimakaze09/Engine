// Verifies the steerable voices play_voice starts, on the null device:
// a looping voice sounds until stop_voice and its handle then goes stale;
// a paused voice is silent, keeps its slot through update_audio and
// resumes; volume, pitch and position change a playing voice and refuse
// invalid values; a one-shot voice's handle goes stale once it ends; a
// voice is stale after its sound unloads, and a stale or forged handle
// does nothing. A held mix is silent and moves no voice, and a voice
// started meanwhile plays whole once it runs. A voice comes from the pool
// play_sound uses, so the pool still runs dry at its size.

#include "engine/audio/audio.h"

#include <cmath>
#include <cstdio>
#include <filesystem>
#include <limits>
#include <system_error>

#include "../test_harness.h"
#include "audio_test_hooks.h"
#include "engine/core/vfs.h"
#include "wav_fixture.h"

namespace {

using namespace engine::audio;

engine::tests::TestContext g_tests;

/// The peak of the next 10 ms the null device mixes, or -1 on failure.
float next_peak() noexcept {
  float peak = -1.0F;
  return audio_mix_null_device(480U, &peak) ? peak : -1.0F;
}

/// Mixes `blocks` blocks of 10 ms, recycling ended voices after each.
void run_blocks(int blocks) noexcept {
  for (int i = 0; i < blocks; ++i) {
    static_cast<void>(next_peak());
    update_audio();
  }
}

VoiceDesc looping_desc() noexcept {
  VoiceDesc desc{};
  desc.params.loop = true;
  return desc;
}

void check_loop_and_stop(SoundHandle level) {
  const VoiceHandle voice = play_voice(level, looping_desc());
  g_tests.check(voice != kInvalidVoice, "a looping voice starts");
  run_blocks(50); // 0.5 s against a 0.2 s sound.
  g_tests.check(voice_active(voice) && (next_peak() > 0.1F),
                "a looping voice sounds past its sound's end");
  stop_voice(voice);
  update_audio();
  g_tests.check(!voice_active(voice) && (next_peak() == 0.0F),
                "stop_voice silences it and its handle goes stale");
  g_tests.check(!set_voice_paused(voice, true) &&
                    !set_voice_position(voice, engine::math::Vec3()) &&
                    !set_voice_volume_pitch(voice, 1.0F, 1.0F),
                "a stale handle changes nothing");
}

void check_pause(SoundHandle level) {
  const VoiceHandle voice = play_voice(level, looping_desc());
  const float playing = next_peak();
  g_tests.check(set_voice_paused(voice, true), "a playing voice pauses");
  run_blocks(30);
  g_tests.check(voice_active(voice) && (next_peak() == 0.0F),
                "a paused voice is silent and keeps its slot");
  g_tests.check(set_voice_paused(voice, false) && (next_peak() == playing),
                "a resumed voice sounds as before");
  stop_voice(voice);
  update_audio();
}

void check_steering(SoundHandle level) {
  const VoiceHandle voice = play_voice(level, looping_desc());
  const float full = next_peak();
  g_tests.check(set_voice_volume_pitch(voice, 0.5F, 1.0F),
                "volume changes on a playing voice");
  // The node graph mixes ahead of what the device has taken (no volume
  // smoothing is configured), so a change is heard from its next block;
  // one 10 ms block is let through before measuring.
  run_blocks(1);
  const float half = next_peak();
  char what[96] = {};
  std::snprintf(what, sizeof(what), "half volume halves the peak (%.4f, %.4f)",
                static_cast<double>(half), static_cast<double>(full));
  // A gain of exactly 0.5 on a constant level is exact in float.
  g_tests.check(half == (0.5F * full), what);
  const float nan = std::numeric_limits<float>::quiet_NaN();
  g_tests.check(!set_voice_volume_pitch(voice, -1.0F, 1.0F) &&
                    !set_voice_volume_pitch(voice, 1.0F, 0.0F) &&
                    !set_voice_volume_pitch(voice, nan, 1.0F) &&
                    !set_voice_position(voice, engine::math::Vec3(nan, 0, 0)),
                "invalid volume, pitch and position are refused");
  g_tests.check(next_peak() == half, "a refused change leaves the voice");
  stop_voice(voice);
  update_audio();
}

void check_positional(SoundHandle level) {
  set_listener(engine::math::Vec3(0.0F, 0.0F, 0.0F),
               engine::math::Vec3(0.0F, 0.0F, -1.0F),
               engine::math::Vec3(0.0F, 1.0F, 0.0F));
  VoiceDesc desc = looping_desc();
  desc.positional = true;
  desc.params.minDistance = 1.0F;
  desc.position = engine::math::Vec3(0.0F, 0.0F, -1.0F);
  const VoiceHandle voice = play_voice(level, desc);
  run_blocks(2);
  const float near = next_peak();
  g_tests.check(set_voice_position(voice, engine::math::Vec3(0.0F, 0.0F, -64.0F)),
                "a positional voice moves");
  run_blocks(10);
  const float far = next_peak();
  char what[96] = {};
  std::snprintf(what, sizeof(what), "moving it away quiets it (%.4f to %.4f)",
                static_cast<double>(near), static_cast<double>(far));
  g_tests.check((near > 0.1F) && (far < (0.25F * near)), what);
  stop_voice(voice);
  update_audio();
}

void check_one_shot_and_unload(SoundHandle level, SoundHandle other) {
  const VoiceHandle once = play_voice(level, VoiceDesc{});
  run_blocks(50);
  g_tests.check((once != kInvalidVoice) && !voice_active(once),
                "a one-shot voice's handle goes stale once it ends");
  const VoiceHandle held = play_voice(other, looping_desc());
  unload_sound(other);
  g_tests.check(!voice_active(held) && (next_peak() == 0.0F),
                "a voice ends with its sound's unload");
  g_tests.check(!voice_active(VoiceHandle{0xFFFFFFFFU}) &&
                    !set_voice_paused(VoiceHandle{1U}, true),
                "a forged handle names no voice");
  VoiceDesc badBus{};
  badBus.bus = static_cast<AudioBus>(7);
  g_tests.check(play_voice(level, badBus) == kInvalidVoice,
                "an out-of-range bus starts nothing");
}

void check_held_mix(SoundHandle level) {
  const VoiceHandle before = play_voice(level, looping_desc());
  const float playing = next_peak();
  set_mix_held(true);
  const VoiceHandle during = play_voice(level, VoiceDesc{});
  bool silent = true;
  for (int i = 0; i < 50; ++i) { // 0.5 s against a 0.2 s sound.
    silent = (next_peak() == 0.0F) && silent;
    update_audio();
  }
  g_tests.check((playing > 0.1F) && silent, "a held mix is silent");
  g_tests.check(voice_active(before) && voice_active(during),
                "no voice ends while the mix is held");
  stop_voice(before);

  set_mix_held(false);
  int heard = 0;
  while (voice_active(during) && (heard < 100)) {
    heard += (next_peak() > 0.1F) ? 1 : 0;
    update_audio();
  }
  char what[96] = {};
  std::snprintf(what, sizeof(what),
                "a voice started under the hold plays whole (%d blocks)",
                heard);
  // 0.2 s is 20 blocks of 10 ms; resampling may spill into one more.
  g_tests.check((heard == 20) || (heard == 21), what);
}

void check_pool_runs_dry(SoundHandle level) {
  int started = 0;
  for (int i = 0; i < 64; ++i) {
    started += (play_voice(level, looping_desc()) != kInvalidVoice) ? 1 : 0;
  }
  g_tests.check(started == 32,
                "voices share the 32-slot pool and the 33rd is refused");
  stop_all();
  update_audio();
}

} // namespace

int main() {
  namespace fs = std::filesystem;
  std::error_code ec{};
  const fs::path scratch = fs::current_path(ec) / "engine_audio_voice_test";
  fs::remove_all(scratch, ec);
  fs::create_directories(scratch, ec);
  AudioConfig config{};
  config.nullDevice = true;
  // 0.2 s of a constant level, so a mix's peak is exact.
  if (ec || !write_wav(scratch / "level.wav", 4410U, 4410U * 2U, 8000) ||
      !write_wav(scratch / "other.wav", 4410U, 4410U * 2U, 8000) ||
      !engine::core::initialize_vfs() ||
      !engine::core::mount("voices", scratch.string().c_str()) ||
      !initialize_audio(config)) {
    std::fprintf(stderr, "the null-device fixture could not be set up\n");
    return 1;
  }
  const SoundHandle level = load_sound("voices/level.wav");
  const SoundHandle other = load_sound("voices/other.wav");
  g_tests.check((level != kInvalidSound) && (other != kInvalidSound),
                "the fixtures load");
  check_loop_and_stop(level);
  check_pause(level);
  check_steering(level);
  check_positional(level);
  check_one_shot_and_unload(level, other);
  check_held_mix(level);
  check_pool_runs_dry(level);
  unload_all_sounds();
  shutdown_audio();
  engine::core::shutdown_vfs();
  fs::remove_all(scratch, ec);
  return g_tests.finish("audio_voice");
}
