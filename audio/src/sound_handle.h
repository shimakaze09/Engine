// Slot handle encoding shared by audio.cpp and its unit test: the
// slot/generation split of the 32-bit SoundHandle and VoiceHandle and the
// generation advance that skips the invalid encoding. Private to the audio
// module; the test includes it to drive the generation counter through its
// wrap without loading eight million sounds.

#pragma once

#include <cstddef>
#include <cstdint>

namespace engine::audio {

inline constexpr std::size_t kMaxSounds = 256U;
/// Longest virtual path a loaded sound is keyed by, terminator included; a
/// longer one is refused whole rather than cut to a different key.
inline constexpr std::size_t kMaxSoundPathBytes = 256U;
inline constexpr unsigned kSoundSlotBits = 9U;
inline constexpr std::uint32_t kSoundSlotMask = (1U << kSoundSlotBits) - 1U;
// A handle packs (generation << kSoundSlotBits) | slotToken into 32 bits, so
// the generation counter must wrap within the bits that survive the encode or
// old slots would eventually mint handles that never validate.
inline constexpr std::uint32_t kSoundGenerationBits = 32U - kSoundSlotBits;
inline constexpr std::uint32_t kSoundGenerationMask =
    (1U << kSoundGenerationBits) - 1U;

static_assert(kMaxSounds < (1U << kSoundSlotBits),
              "slot tokens (slot + 1) must fit the handle slot bits");

/// Advances a generation counter within the handle-encodable width,
/// skipping zero.
constexpr std::uint32_t
next_sound_generation(std::uint32_t generation) noexcept {
  generation = (generation + 1U) & kSoundGenerationMask;
  if (generation == 0U) {
    generation = 1U;
  }
  return generation;
}

/// The id a handle to `slot` at `generation` carries: the generation above
/// the slot's token (slot + 1), so no live slot encodes as 0.
constexpr std::uint32_t encode_slot_handle(std::size_t slot,
                                           std::uint32_t generation) noexcept {
  return (generation << kSoundSlotBits) | static_cast<std::uint32_t>(slot + 1U);
}

/// Splits a handle id into its slot and generation; false for the invalid
/// encoding, a zero generation, or a slot at or past `slotCount`.
constexpr bool decode_slot_handle(std::uint32_t id, std::size_t slotCount,
                                  std::size_t *slot,
                                  std::uint32_t *generation) noexcept {
  const std::uint32_t slotToken = id & kSoundSlotMask;
  *generation = id >> kSoundSlotBits;
  if ((slotToken == 0U) || (slotToken > slotCount) || (*generation == 0U)) {
    return false;
  }
  *slot = slotToken - 1U;
  return true;
}

} // namespace engine::audio
