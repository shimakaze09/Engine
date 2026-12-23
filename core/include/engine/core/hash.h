// FNV-1a hash primitives shared engine-wide (replaces per-module copies of
// the constants and loops in event bus, world name lookup, asset ids, shader
// variant keys, and shadow cache keys), and the text files record a 64-bit
// hash as.

#pragma once

#include <cstddef>
#include <cstdint>

namespace engine::core {

inline constexpr std::uint32_t kFnv1a32Offset = 2166136261U;
inline constexpr std::uint32_t kFnv1a32Prime = 16777619U;
inline constexpr std::uint64_t kFnv1a64Offset = 14695981039346656037ULL;
inline constexpr std::uint64_t kFnv1a64Prime = 1099511628211ULL;

/// Appends one byte to a 32-bit FNV-1a hash.
constexpr std::uint32_t fnv1a_32_append(std::uint32_t hash,
                                        std::uint8_t byte) noexcept {
  hash ^= static_cast<std::uint32_t>(byte);
  return hash * kFnv1a32Prime;
}

/// 32-bit FNV-1a of a null-terminated string; null hashes like "".
constexpr std::uint32_t fnv1a_32(const char *text) noexcept {
  std::uint32_t hash = kFnv1a32Offset;
  if (text != nullptr) {
    for (; *text != '\0'; ++text) {
      hash = fnv1a_32_append(hash, static_cast<std::uint8_t>(*text));
    }
  }
  return hash;
}

/// Appends one byte to a 64-bit FNV-1a hash.
constexpr std::uint64_t fnv1a_64_append(std::uint64_t hash,
                                        std::uint8_t byte) noexcept {
  hash ^= static_cast<std::uint64_t>(byte);
  return hash * kFnv1a64Prime;
}

/// 64-bit FNV-1a of a null-terminated string; null hashes like "".
constexpr std::uint64_t fnv1a_64(const char *text) noexcept {
  std::uint64_t hash = kFnv1a64Offset;
  if (text != nullptr) {
    for (; *text != '\0'; ++text) {
      hash = fnv1a_64_append(hash, static_cast<std::uint8_t>(*text));
    }
  }
  return hash;
}

/// Folds one whole 64-bit value into an FNV-1a-style hash in a single step.
/// NOTE: word-wise, not byte-classic FNV — used for in-memory cache keys
/// where speed matters and the exact byte sequence does not.
constexpr std::uint64_t fnv1a_64_append_u64(std::uint64_t hash,
                                            std::uint64_t value) noexcept {
  hash ^= value;
  return hash * kFnv1a64Prime;
}

/// The digits of a 64-bit value in hexadecimal, leading zeros included.
inline constexpr std::size_t kHexU64Digits = 16U;

/// A 64-bit value as text: 16 lowercase hex digits and a terminator.
struct HexU64 final {
  char text[kHexU64Digits + 1U] = {};
};

/// `value` as the files that record a hash or an id spell it.
constexpr HexU64 hex_u64(std::uint64_t value) noexcept {
  HexU64 hex{};
  for (std::size_t i = 0U; i < kHexU64Digits; ++i) {
    const std::size_t shift = (kHexU64Digits - 1U - i) * 4U;
    hex.text[i] = "0123456789abcdef"[(value >> shift) & 0xFU];
  }
  return hex;
}

/// Reads back what hex_u64 wrote: the `length` characters at `text`, which
/// are 16 hex digits of either letter case. False, with `*out` as it was, for
/// any other length or character, and for null.
constexpr bool parse_hex_u64(const char *text, std::size_t length,
                             std::uint64_t *out) noexcept {
  if ((text == nullptr) || (out == nullptr) || (length != kHexU64Digits)) {
    return false;
  }
  std::uint64_t value = 0U;
  for (std::size_t i = 0U; i < kHexU64Digits; ++i) {
    const char digit = text[i];
    std::uint64_t nibble = 0U;
    if ((digit >= '0') && (digit <= '9')) {
      nibble = static_cast<std::uint64_t>(digit - '0');
    } else if ((digit >= 'a') && (digit <= 'f')) {
      nibble = static_cast<std::uint64_t>(digit - 'a') + 10U;
    } else if ((digit >= 'A') && (digit <= 'F')) {
      nibble = static_cast<std::uint64_t>(digit - 'A') + 10U;
    } else {
      return false;
    }
    value = (value << 4U) | nibble;
  }
  *out = value;
  return true;
}

} // namespace engine::core
