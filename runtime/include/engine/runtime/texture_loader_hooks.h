// Declares how a runtime system that holds assets loads and releases the
// textures they name: the renderer's texture loader in the running engine,
// a stand-in in tests, so the system itself never reaches the renderer's
// texture store.

#pragma once

#include "engine/renderer/texture_handle.h"

namespace engine::runtime {

/// A texture load and its paired release. A null load leaves every
/// texture unloaded; `userData` goes to both calls.
struct TextureLoaderHooks final {
  renderer::TextureHandle (*load)(const char *virtualPath,
                                  void *userData) noexcept = nullptr;
  void (*release)(renderer::TextureHandle texture,
                  void *userData) noexcept = nullptr;
  void *userData = nullptr;
};

} // namespace engine::runtime
