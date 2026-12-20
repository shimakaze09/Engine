// Declares the production loaders the frame pipeline hands to material,
// particle and scene-environment loading: textures through the renderer's
// synchronous loader, and a scene's equirectangular .hdr environment as a
// cubemap. Each is called on the main thread, which owns the render
// device; tests hand their own loaders in their place.

#pragma once

#include "engine/renderer/asset_database.h"
#include "engine/renderer/asset_manager.h"
#include "engine/renderer/texture_loader.h"
#include "engine/runtime/texture_loader_hooks.h"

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

/// Brings every loaded material up to date for render prep, with the
/// loaders above and the live backend's programs, in the order each step
/// needs: a texture no material names gives its record and device
/// texture back first, so the texture resolve finds the room; each set
/// texture slot then resolves, loading only a texture no material has
/// tried; each material naming an authored surface finds the program it
/// draws through; and each material's parameter block follows its values
/// and that program's declaration. Main thread, once per frame.
void resolve_materials_production(
    renderer::AssetDatabase *database,
    const content::AssetCatalog *catalog) noexcept;

/// The editor's asset hot reload, on the hot reload poll (main thread).
/// Every program whose cooked binaries changed relinks, and a material's
/// authored program that had not loaded loads once its surface has
/// cooked. A mesh whose cook stamp changed queues a reload the next
/// assets stage runs, which keeps the previous mesh serving when the new
/// one does not load. A changed texture reloads, and the materials using
/// it resolve again at once: the assets stage has already resolved this
/// frame, so render prep would otherwise draw it without the texture.
void reload_assets_production(renderer::AssetManager *manager,
                              renderer::AssetDatabase *database,
                              content::AssetCatalog *catalog) noexcept;

/// EnvironmentLoadFn: the equirectangular .hdr at `virtualPath` as a
/// cubemap of 256-pixel faces, which the prefilter and irradiance bakes
/// read from.
renderer::TextureHandle
load_scene_environment_production(const char *virtualPath,
                                  void *userData) noexcept;

/// The texture loader the pipeline's particle emitters use: a Particle
/// System's texture is colour, authored in sRGB, as a base colour map is.
TextureLoaderHooks production_particle_textures() noexcept;

/// The texture loader the pipeline's camera Post Profiles use: a grading
/// LUT holds display-encoded colours as data, so it loads linear, never
/// decoded from sRGB, unless its import settings say otherwise.
TextureLoaderHooks production_grading_lut_textures() noexcept;

} // namespace engine::runtime
