// How many of a hash table's slots a lookup visits, for the suites of the
// tables that promise a bounded lookup.

#pragma once

#include <cstddef>
#include <cstdint>
#include <type_traits>

#include "engine/core/fixed_hash_table.h"

namespace engine::core {

struct FixedHashTableTestAccess final {
  /// Slots a lookup of `key` visits, hit or miss: the table's cost for it.
  template <typename Key, typename Value, std::size_t Capacity>
  static std::size_t
  probe_length(const FixedHashTable<Key, Value, Capacity> &table,
               std::type_identity_t<Key> key) noexcept {
    using Table = FixedHashTable<Key, Value, Capacity>;
    std::size_t slot = Table::home_slot(key);
    for (std::size_t probe = 0U; probe < Capacity; ++probe) {
      const std::uint8_t state = table.m_states[slot];
      if ((state == Table::kEmpty) ||
          ((state == Table::kOccupied) && (table.m_keys[slot] == key))) {
        return probe + 1U;
      }
      slot = (slot + 1U) % Capacity;
    }
    return Capacity;
  }
};

} // namespace engine::core
