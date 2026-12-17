// Declares per-frame scene data collection: renderer light/capture gathering
// and the diagnostics counters the pipeline logs.

#pragma once

#include <cstddef>

#include "engine/renderer/asset_database.h"
#include "engine/renderer/command_buffer.h"

namespace engine {

namespace runtime {
class World;
}

/// Mesh asset counts per lifecycle state, for diagnostics.
struct MeshAssetStateCounts final {
  std::size_t ready = 0U;
  std::size_t loading = 0U;
  std::size_t failed = 0U;
};

/// Total mesh components, for diagnostics.
std::size_t count_mesh_components(const runtime::World &world) noexcept;

/// Tallies mesh assets by state, for diagnostics.
MeshAssetStateCounts
count_mesh_asset_states(const renderer::AssetDatabase *assets) noexcept;

/// Mesh components whose assets are Ready, for diagnostics.
std::size_t
count_ready_mesh_components(const runtime::World &world,
                            const renderer::AssetDatabase *assets) noexcept;

/// Gathers the world's lights into the renderer's scene light data.
renderer::SceneLightData
collect_scene_lights(const runtime::World &world) noexcept;

/// What decides when the reflection probes bake again: a probe captures
/// what the world held when it baked, so a new scene, or the end of the
/// loads a scene started, captures every probe again.
struct ProbeBakeWatch final {
  std::uint32_t contentEpoch = 0U;
  bool epochSeen = false;
  bool assetsWereLoading = false;
};

/// Records this frame's world content epoch and whether assets are still
/// loading, and returns true when the probes should bake again: the epoch
/// moved since the last frame, or the loads have just finished.
bool probe_bake_due(ProbeBakeWatch *watch, std::uint32_t contentEpoch,
                    bool assetsLoading) noexcept;

/// Gathers the world's reflection probes into renderer requests: every
/// probe when they fit `capacity`, otherwise the `capacity` whose boxes lie
/// nearest `cameraPosition` (ties to the earlier probe). Requests keep the
/// world's dense order. Returns the count written.
std::size_t collect_reflection_probes(const runtime::World &world,
                                      const math::Vec3 &cameraPosition,
                                      renderer::ReflectionProbeRequest *out,
                                      std::size_t capacity) noexcept;

/// Gathers enabled scene-capture requests; returns the count written.
std::size_t collect_scene_captures(const runtime::World &world,
                                   renderer::SceneCaptureRequest *outRequests,
                                   std::size_t capacity) noexcept;

} // namespace engine
