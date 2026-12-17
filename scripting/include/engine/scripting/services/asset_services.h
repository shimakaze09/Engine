// The asset and scene operations scripting's bindings call: saving a
// scene or prefab, instantiating a prefab, streaming an asset, an asset's
// persistent identity, and recording a script reload on the catalog.

#pragma once

#include "engine/scripting/services/service_types.h"
#include "engine/core/asset_identity.h"

namespace engine::scripting {

/// Asset and scene operations the runtime provides to scripting; null
/// until bound.
struct AssetServices {
  bool (*save_scene)(const runtime::World *world,
                     const char *path) noexcept = nullptr;
  bool (*save_prefab)(const runtime::World *world, core::Entity entity,
                      const char *path) noexcept = nullptr;
  core::Entity (*instantiate_prefab)(runtime::World *world,
                                     const char *path) noexcept = nullptr;

  // Async asset streaming. Returns an opaque handle index (0xFFFFFFFF =
  // invalid). priority: 0=Low, 1=Normal, 2=High, 3=Immediate.
  std::uint32_t (*load_asset_async)(const char *path,
                                    std::uint8_t priority) noexcept = nullptr;
  bool (*is_asset_ready)(std::uint32_t handleIndex) noexcept = nullptr;

  // The persistent identity the catalog holds for an asset id, or a nil
  // reference when the asset carries none. A script that points a
  // component at an asset stores this beside the id: the id says where
  // the bytes are this session, the reference is what a saved scene
  // names, so a component assigned from Lua survives a save and reload.
  core::AssetRef (*asset_ref_for_id)(std::uint64_t assetId) noexcept =
      nullptr;

  // The inverse: the id this session addresses the asset whose persistent
  // identity is `ref` by, or 0 when no catalogued asset carries it. How an
  // asset script property becomes the id engine.set_mesh and the other
  // asset bindings take.
  std::uint64_t (*asset_id_for_ref)(const core::AssetRef &ref) noexcept =
      nullptr;

  // Records on the asset catalog that the script at `path` reloaded and
  // committed (content::note_asset_reloaded); nothing when the catalog
  // does not hold it. Called only after a reload commits.
  void (*note_script_reloaded)(const char *path) noexcept = nullptr;
};

} // namespace engine::scripting
