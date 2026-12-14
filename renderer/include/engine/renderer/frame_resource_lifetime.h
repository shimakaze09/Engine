// Declares the lifetime of a frame resource: the rows of a view's frame
// across which a target holding it must keep its contents, which decides
// what targets can share a texture.

#pragma once

#include <cstddef>

namespace engine::renderer {

/// The rows of a view's frame across which a texture's contents must hold:
/// from the first row that writes or reads its frame resource to the last,
/// as frame_resource_lifetime (frame_pass.h) gives them. `used` is false
/// for a lifetime nothing gave, whose texture shares with nothing.
struct FrameResourceLifetime final {
  std::size_t first = 0U;
  std::size_t last = 0U;
  bool used = false;

  friend constexpr bool operator==(const FrameResourceLifetime &,
                                   const FrameResourceLifetime &) = default;
};

} // namespace engine::renderer
