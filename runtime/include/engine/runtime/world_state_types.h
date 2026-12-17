// Declares the value types a World reports its state through and draws
// persistent ids from: the per-section state hash and the persistent-id
// source with its stream.

#pragma once

#include <cstdint>

namespace engine::runtime {

/// The fold's running value after each section of state_hash, so a
/// divergence between two runs or platforms is localised to the section
/// that first differs.
struct StateHashSections final {
  std::uint64_t entities = 0U;
  std::uint64_t transforms = 0U;
  std::uint64_t rigidBodies = 0U;
  std::uint64_t physics = 0U;
  std::uint64_t timers = 0U;
  std::uint64_t animation = 0U;
  /// Where the gameplay random stream stands. Part of the hash because a
  /// run that has drawn a different number of values will diverge on its
  /// next draw even when everything else still matches, and a divergence
  /// that only appears later is the expensive kind to chase.
  std::uint64_t random = 0U;
};

/// Where create_entity draws the persistent id a caller does not supply.
enum class PersistentIdSource : std::uint8_t {
  /// The next unused id after the last one handed out. Deterministic: what
  /// play and every runtime spawn use, and the default.
  Sequential,
  /// An unused id from a caller-seeded pseudo-random stream over the whole
  /// 32-bit range. For authoring: two people who each add an entity to one
  /// scene on separate branches take different ids (a collision needs about
  /// nA * nB / 2^32 luck), and an id a saved scene once held is not handed
  /// out again after a reload, as Unity's random fileIDs are not.
  Scattered,
};

/// A World's persistent-id source and the stream state it draws from.
struct PersistentIdPolicy final {
  PersistentIdSource source = PersistentIdSource::Sequential;
  std::uint64_t streamState = 0U;
};

} // namespace engine::runtime
