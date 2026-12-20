// Implements the frame pipeline's production loaders declared in
// pipeline_production_loaders.h.

#include "pipeline_production_loaders.h"

#include "engine/renderer/authored_programs.h"
#include "engine/renderer/material_loader.h"
#include "engine/renderer/mesh_hot_reload.h"
#include "engine/renderer/texture_hot_reload.h"
#include "engine/renderer/program_parameters.h"
#include "engine/renderer/shader_system.h"

#include <cstdint>

namespace engine::runtime {

namespace {

/// Face size of the cubemap a scene's environment map loads to; the
/// prefilter and irradiance bakes read from it.
constexpr std::int32_t kSceneEnvironmentFaceSize = 256;

/// MaterialProgramAcquireFn: the live backend's program id for the
/// authored surface `surface` cooked beside `surfacePath`.
renderer::AcquiredProgram
acquire_material_program_production(std::uint64_t surface,
                                    const char *surfacePath,
                                    void * /*userData*/) noexcept {
  return renderer::acquire_authored_program(surface, surfacePath);
}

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

namespace {

renderer::TextureHandle load_particle_texture(const char *virtualPath,
                                              void * /*userData*/) noexcept {
  return renderer::load_texture(virtualPath, renderer::TextureColorSpace::Srgb);
}

void release_loaded_texture(renderer::TextureHandle handle,
                            void * /*userData*/) noexcept {
  renderer::unload_texture(handle);
}

renderer::TextureHandle load_grading_lut(const char *virtualPath,
                                         void * /*userData*/) noexcept {
  return renderer::load_texture(virtualPath,
                                renderer::TextureColorSpace::Linear);
}

} // namespace

TextureLoaderHooks production_particle_textures() noexcept {
  return TextureLoaderHooks{&load_particle_texture, &release_loaded_texture,
                            nullptr};
}

TextureLoaderHooks production_grading_lut_textures() noexcept {
  return TextureLoaderHooks{&load_grading_lut, &release_loaded_texture,
                            nullptr};
}

void resolve_materials_production(
    renderer::AssetDatabase *database,
    const content::AssetCatalog *catalog) noexcept {
  static_cast<void>(renderer::release_unreferenced_textures(
      database, &release_material_texture_production, nullptr));
  static_cast<void>(renderer::resolve_material_textures(
      database, catalog, &load_material_texture_production, nullptr));
  static_cast<void>(renderer::resolve_material_programs(
      database, catalog, &acquire_material_program_production, nullptr));
  static_cast<void>(renderer::bind_material_parameters(
      database, catalog, renderer::program_parameter_store()));
}

void reload_assets_production(renderer::AssetManager *manager,
                              renderer::AssetDatabase *database,
                              content::AssetCatalog *catalog) noexcept {
  renderer::check_shader_reload();
  static_cast<void>(renderer::recheck_material_programs(
      database, catalog, &acquire_material_program_production, nullptr));
  static_cast<void>(renderer::poll_mesh_changes(manager, database));
  if (renderer::poll_texture_changes(database, catalog,
                                     &load_material_texture_production,
                                     &release_material_texture_production,
                                     nullptr) != 0U) {
    static_cast<void>(renderer::resolve_material_textures(
        database, catalog, &load_material_texture_production, nullptr));
  }
}

} // namespace engine::runtime
