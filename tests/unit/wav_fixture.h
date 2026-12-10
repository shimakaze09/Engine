// Writes the small PCM WAV files the audio suites load: a header whose
// data chunk may claim more bytes than follow it, and a constant sample
// level, so a mix's peak is exact.

#pragma once

#include <cstdint>
#include <cstdio>
#include <filesystem>
#include <vector>

inline void put_le(std::vector<std::uint8_t> &out, std::uint32_t value,
                   std::size_t bytes) {
  for (std::size_t i = 0U; i < bytes; ++i) {
    out.push_back(static_cast<std::uint8_t>((value >> (8U * i)) & 0xFFU));
  }
}

/// Writes a 16-bit PCM WAV of `frames` frames, every sample `value`
/// (silent by default), mono at 22050 Hz unless told otherwise, whose data
/// chunk header claims `claimedDataBytes`; the claim is what a decoder
/// derives its frame count from, so it can exceed the bytes present.
inline bool write_wav(const std::filesystem::path &path, std::uint32_t frames,
                      std::uint32_t claimedDataBytes, std::int16_t value = 0,
                      std::uint32_t channels = 1U,
                      std::uint32_t sampleRate = 22050U) {
  const std::uint32_t blockAlign = channels * 2U;
  std::vector<std::uint8_t> bytes;
  bytes.insert(bytes.end(), {'R', 'I', 'F', 'F'});
  put_le(bytes, 36U + claimedDataBytes, 4U);
  bytes.insert(bytes.end(), {'W', 'A', 'V', 'E', 'f', 'm', 't', ' '});
  put_le(bytes, 16U, 4U);
  put_le(bytes, 1U, 2U); // PCM
  put_le(bytes, channels, 2U);
  put_le(bytes, sampleRate, 4U);
  put_le(bytes, sampleRate * blockAlign, 4U);
  put_le(bytes, blockAlign, 2U);
  put_le(bytes, 16U, 2U);
  bytes.insert(bytes.end(), {'d', 'a', 't', 'a'});
  put_le(bytes, claimedDataBytes, 4U);
  for (std::uint32_t i = 0U; i < (frames * channels); ++i) {
    put_le(bytes, static_cast<std::uint16_t>(value), 2U);
  }
  std::FILE *file = nullptr;
#ifdef _WIN32
  if (fopen_s(&file, path.string().c_str(), "wb") != 0) {
    file = nullptr;
  }
#else
  file = std::fopen(path.string().c_str(), "wb");
#endif
  if (file == nullptr) {
    return false;
  }
  const bool ok =
      std::fwrite(bytes.data(), 1U, bytes.size(), file) == bytes.size();
  return (std::fclose(file) == 0) && ok;
}

