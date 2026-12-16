// Declares the bootstrap content surface the pipeline initializes with:
// the built-in primitive mesh ids and the default-scene builders.

#pragma once

#include "engine/renderer/asset_database.h"

namespace engine {

namespace runtime {
class World;
struct EditorBridge;
}
namespace content {
struct AssetRequestQueue;
}
namespace renderer {
// The queue container is content-owned; this keeps the
// established renderer service vocabulary in the signatures below.
using AssetManager = content::AssetRequestQueue;
struct GpuMeshRegistry;
}

/// Asset ids of the built-in procedural meshes registered at bootstrap.
struct BootstrapMeshIds final {
  content::AssetId bootstrap = content::kInvalidAssetId;
  content::AssetId plane = content::kInvalidAssetId;
  content::AssetId cube = content::kInvalidAssetId;
  content::AssetId sphere = content::kInvalidAssetId;
  content::AssetId cylinder = content::kInvalidAssetId;
  content::AssetId capsule = content::kInvalidAssetId;
  content::AssetId pyramid = content::kInvalidAssetId;
  content::AssetId grass = content::kInvalidAssetId;
};

/// Loads the sample mesh asset and registers every built-in primitive,
/// then catalogues the mounted content and loads the project's materials,
/// naming those two stages on `bridge`'s loading screen (null shows
/// none). False when the sample mesh cannot be found.
bool load_bootstrap_meshes(renderer::AssetManager *assetManager,
                           renderer::AssetDatabase *assetDatabase,
                           content::AssetCatalog *catalog,
                           renderer::GpuMeshRegistry *meshRegistry,
                           BootstrapMeshIds *out,
                           const runtime::EditorBridge *bridge) noexcept;

/// Creates the startup scene, matching assets/main.scene: a "Main Camera"
/// and a "Directional Light", and nothing else, as Unity's empty 3D
/// template holds.
void create_bootstrap_scene(runtime::World *world) noexcept;

} // namespace engine
