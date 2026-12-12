// Declares the production loaders the frame pipeline hands to material,
// particle and scene-environment loading: textures through the renderer's
// synchronous loader, and a scene's equirectangular .hdr environment as a
// cubemap. Each is called on the main thread, which owns the render
// device; tests hand their own loaders in their place.

#pragma once

#include "engine/renderer/texture_loader.h"
#include "engine/runtime/particle_emitters.h"

namespace engine::runtime {

/// MaterialTextureLoadFn: the texture at `virtualPath` in `space`, as
/// every other texture consumer (skybox, character textures) loads it.
renderer::TextureHandle
load_material_texture_production(const char *virtualPath,
                                 renderer::TextureColorSpace space,
                                 void *userData) noexcept;

/// The release paired with load_material_texture_production.
void release_material_texture_production(renderer::TextureHandle handle,
                                         void *userData) noexcept;

/// EnvironmentLoadFn: the equirectangular .hdr at `virtualPath` as a
/// cubemap of 256-pixel faces, which the prefilter and irradiance bakes
/// read from.
renderer::TextureHandle
load_scene_environment_production(const char *virtualPath,
                                  void *userData) noexcept;

/// The texture loader the pipeline's particle emitters use: a Particle
/// System's texture is colour, authored in sRGB, as a base colour map is.
ParticleTextureLoader production_particle_textures() noexcept;

} // namespace engine::runtime
