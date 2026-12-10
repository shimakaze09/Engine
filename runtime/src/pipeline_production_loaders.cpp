// Implements the frame pipeline's production loaders declared in
// pipeline_production_loaders.h.

#include "pipeline_production_loaders.h"

#include <cstdint>

namespace engine::runtime {

namespace {

/// Face size of the cubemap a scene's environment map loads to; the
/// prefilter and irradiance bakes read from it.
constexpr std::int32_t kSceneEnvironmentFaceSize = 256;

} // namespace

renderer::TextureHandle
load_material_texture_production(const char *virtualPath,
                                 renderer::TextureColorSpace space,
                                 void * /*userData*/) noexcept {
  return renderer::load_texture(virtualPath, space);
}

void release_material_texture_production(renderer::TextureHandle handle,
                                         void * /*userData*/) noexcept {
  renderer::unload_texture(handle);
}

renderer::TextureHandle
load_scene_environment_production(const char *virtualPath,
                                  void * /*userData*/) noexcept {
  return renderer::load_hdr_equirect_cubemap(virtualPath,
                                             kSceneEnvironmentFaceSize);
}

} // namespace engine::runtime
