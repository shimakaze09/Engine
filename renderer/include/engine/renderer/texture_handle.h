// The handle a loaded texture is known by: a component of its own below
// the texture loader, so the loader's private handle codec can build
// handles without depending on the loader that uses it.

#pragma once

#include <cstdint>

namespace engine::renderer {

/// Opaque id of a loaded texture (0 = invalid).
struct TextureHandle final {
  std::uint32_t id = 0U;

  friend constexpr bool operator==(const TextureHandle &,
                                   const TextureHandle &) = default;
};

inline constexpr TextureHandle kInvalidTextureHandle{};

} // namespace engine::renderer
