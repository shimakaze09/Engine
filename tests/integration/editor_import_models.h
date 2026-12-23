// Declares what the suites that import models share on top of the project they
// copy them into (editor_import_project.h): a model of several materials, the
// files a cook makes of one and copying them as a file manager does, its
// import settings, where the catalog has what it was cooked to, and placing it
// in the scene.

#pragma once

#include <span>
#include <string>
#include <system_error>

#include "editor_asset_place.h"
#include "editor_reimport.h"
#include "engine/content/asset_identity.h"
#include "engine/content/asset_sidecar.h"
#include "engine/runtime/editor_asset_service.h"
#include "engine/runtime/world.h"

#include "editor_import_project.h"

#ifndef ENGINE_TEST_MATERIALS_GLTF
#error "ENGINE_TEST_MATERIALS_GLTF names a model of four named materials"
#endif

namespace engine::tests::import_project {

/// The files of a model an author knows of, and those its cook makes beside
/// them.
inline constexpr const char *kSourceFiles[] = {".gltf", ".gltf.meta", ".bin"};
inline constexpr const char *kCookedFiles[] = {
    ".mesh", ".mesh.cookmeta", ".mesh.cookstamp", ".mesh.hull", ".prefab"};

/// Copies `files` of the project's model `from` to the model `to`, as copying
/// its folder with a file manager does.
inline bool copy_files(const std::string &from, const std::string &to,
                       std::span<const char *const> files) {
  bool copied = true;
  for (const char *file : files) {
    copied = write_bytes((to + file).c_str(),
                         read_bytes(in_project((from + file).c_str()))) &&
             copied;
  }
  return copied;
}

/// Those a cook makes in the hidden folder beside them.
inline constexpr const char *kPictureFiles[] = {".mesh.png", ".mesh.checksum"};

/// The model `base` as the files of its mesh's picture are named.
inline std::string picture_base(const std::string &base) {
  const fs::path model = base;
  return (model.parent_path() / ".thumbnails" / model.filename())
      .generic_string();
}

/// Copies all that the cook of the project's model `from` made to the model
/// `to`, its picture included, as copying the whole folder does.
inline bool copy_cook(const std::string &from, const std::string &to) {
  return copy_files(from, to, kCookedFiles) &&
         copy_files(picture_base(from), picture_base(to), kPictureFiles);
}

/// The bytes of all that the cook of the model `base` made, but its picture.
inline std::string cooked_bytes(const std::string &base) {
  std::string bytes{};
  for (const char *file : kCookedFiles) {
    bytes += read_bytes(in_project((base + file).c_str()));
  }
  return bytes;
}

inline bool remove_from_project(const char *relative) {
  std::error_code ec{};
  return (fs::remove_all(in_project(relative), ec) > 0U) && !ec;
}

/// Puts the project's asset at `relative` in the scene, as the Inspector's
/// Place in Scene does, and returns the id of the mesh it shows; 0 when it
/// was not placed.
inline engine::content::AssetId place(const char *relative) {
  const engine::editor::AssetIndexEntry *entry = listed(relative);
  engine::runtime::MeshComponent mesh{};
  const bool placed = (entry != nullptr) &&
                      editor_session().world->get_mesh_component(
                          engine::editor::execute_asset_place(*entry), &mesh);
  return placed ? mesh.meshAssetId : 0U;
}

/// Cooks the model at `relative` at twice its size, as an author does with
/// its import settings and Reimport.
inline bool reimport_doubled(engine::EnginePipeline &pipeline,
                             const char *relative) {
  const std::string path = in_project(relative).string();
  engine::content::AssetSidecar sidecar{};
  if (engine::content::read_asset_sidecar(path.c_str(), &sidecar) !=
      engine::content::SidecarReadResult::Ok) {
    return false;
  }
  sidecar.hasMeshImport = true;
  sidecar.meshImport.scaleFactor = 2.0F;
  if (!engine::content::write_asset_sidecar(path.c_str(), sidecar)) {
    return false;
  }
  const auto id = editor_session().reimport.request(path.c_str());
  if (!id.has_value() || !settle(pipeline)) {
    return false;
  }
  const engine::editor::ReimportJob *job = editor_session().reimport.find(*id);
  return (job != nullptr) &&
         (job->state == engine::editor::ReimportState::Succeeded);
}

/// Copies a model of four materials into the project as `base`.gltf, with the
/// identity `guid` and import settings that cook each material to a file of
/// its own.
inline bool copy_model_with_materials(const std::string &base,
                                      const std::string &guid) {
  return write_bytes((base + ".gltf").c_str(),
                     read_bytes(ENGINE_TEST_MATERIALS_GLTF)) &&
         write_bytes((base + ".gltf.meta").c_str(),
                     "{\"schemaVersion\": 1, \"guid\": \"" + guid +
                         "\", \"importSettings\": "
                         "{\"primitivesAsSections\": true}}\n");
}

/// Where the catalog has the asset `part` of the project's model at `model`;
/// empty when it has none.
inline std::string path_of(const char *model, const char *part) {
  char path[512] = {};
  return engine::runtime::editor_asset_display_path(
             engine::runtime::editor_asset_id(
                 {guid_of(model), engine::content::asset_local_id(part)}),
             path, sizeof(path))
             ? std::string(path)
             : std::string{};
}

} // namespace engine::tests::import_project
