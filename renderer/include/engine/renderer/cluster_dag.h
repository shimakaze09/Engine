// Declares the cluster DAG a dense mesh is cooked into for virtualized
// geometry, as Unreal's Nanite cooks one: the mesh cut into clusters of
// at most kMaxClusterTriangles triangles, neighbouring clusters grouped,
// each group simplified to about half its triangles with its outer
// boundary (and the mesh's own open border) locked and cut into clusters
// again, pass after pass up to a few roots; a group that cannot shed 15%
// of its triangles leaves its clusters to be grouped afresh next pass.
// Every cluster carries two levels of detail: the error and
// bounds of the simplification that made it ("self"), and those of the
// simplification that replaces it ("parent"). A view draws a cluster when
// its own error projects under the threshold and its parent's does not;
// clusters of one group share their parent, and the errors grow and the
// bounds nest up the graph, so every view selects a crack-free cut.
//
// The builder is offline cook work: it allocates freely and is
// deterministic, the same input giving the same bytes on every platform.
// Vertices are never moved or added: a coarser level reuses a subset of
// the mesh's own vertices, so every cluster indexes one shared vertex
// array.

#pragma once

#include <cstddef>
#include <cstdint>
#include <vector>

#include "engine/math/vec3.h"

namespace engine::renderer {

/// Triangles one cluster holds at most: Nanite's 128, which fills a GPU
/// wave's worth of triangle lanes.
inline constexpr std::uint32_t kMaxClusterTriangles = 128U;
/// Clusters one group holds at most when it is simplified together.
inline constexpr std::uint32_t kMaxGroupClusters = 4U;
/// The cooked form's revision; any other is refused.
inline constexpr std::uint32_t kClusterDagVersion = 1U;
/// A group or cluster index that names none.
inline constexpr std::uint32_t kNoClusterGroup = 0xFFFFFFFFU;

/// A level of detail: the sphere its error is measured from and the error
/// itself, the largest distance, in the mesh's units, its surface lies
/// from the full-detail surface. An infinite error never projects under
/// any threshold.
struct ClusterLod final {
  math::Vec3 center{};
  float radius = 0.0F;
  float error = 0.0F;
};

/// One cluster: triangleCount triangles at dag.indices[firstIndex...], three
/// vertex indices each.
struct ClusterDagCluster final {
  std::uint32_t firstIndex = 0U;
  std::uint32_t triangleCount = 0U;
  /// 0 for the mesh's own triangles, else the pass that made it.
  std::uint32_t level = 0U;
  /// The group that simplifies it, or kNoClusterGroup for a root.
  std::uint32_t group = kNoClusterGroup;
  /// The simplification that made it (zero error at level 0).
  ClusterLod self{};
  /// The simplification that replaces it (infinite error for a root).
  ClusterLod parent{};
  /// The sphere bounding its own triangles, for culling.
  math::Vec3 boundsCenter{};
  float boundsRadius = 0.0F;
};

/// The graph: the mesh's vertices, every cluster's triangles, and the
/// clusters themselves, finest level first.
struct ClusterDag final {
  std::vector<math::Vec3> positions{};
  std::vector<std::uint32_t> indices{};
  std::vector<ClusterDagCluster> clusters{};
  /// Levels built, counting the mesh's own as one.
  std::uint32_t levelCount = 0U;
};

/// Why a build was refused.
enum class ClusterDagError : std::uint8_t {
  None,
  /// No triangles, or an index count that is not a multiple of three.
  EmptyMesh,
  /// An index past the vertex count, or a position that is not finite.
  InvalidMesh,
};

/// Builds the graph of `indexCount / 3` triangles over `vertexCount`
/// positions. Degenerate triangles (two equal indices) are dropped.
/// Returns ClusterDagError::None and fills `*out`, or the reason with
/// `*out` unchanged. Deterministic; allocates.
ClusterDagError build_cluster_dag(const math::Vec3 *positions,
                                  std::size_t vertexCount,
                                  const std::uint32_t *indices,
                                  std::size_t indexCount, ClusterDag *out);

/// The projected error of `lod` seen from `eye` with `projectionScale`
/// pixels per unit of error at unit distance (the image height over twice
/// the tangent of half the vertical field of view): error divided by the
/// distance to the sphere, times the scale. Zero for a zero error; an eye
/// inside the sphere projects an infinite error, so nothing about it is
/// ever coarsened. Does not allocate.
float projected_cluster_error(const ClusterLod &lod, const math::Vec3 &eye,
                              float projectionScale) noexcept;

/// Appends to `*outClusters` the index of every cluster a view from `eye`
/// draws at `thresholdPixels`: those whose own error projects at or under
/// the threshold and whose parent's projects over it. The CPU reference
/// of the GPU selection, and the selection a backend without compute
/// draws with. Allocates only by growing `*outClusters`.
void select_clusters(const ClusterDag &dag, const math::Vec3 &eye,
                     float projectionScale, float thresholdPixels,
                     std::vector<std::uint32_t> *outClusters);

/// Serializes `dag` into `*out` (replacing its contents) in the cooked
/// form: a "CDAG" header and version, then every array, little-endian,
/// so the same graph writes the same bytes on every platform.
void write_cluster_dag(const ClusterDag &dag, std::vector<std::uint8_t> *out);

/// Reads the cooked form `bytes` back; false, leaving `*out` unchanged,
/// for a wrong magic or version, a size other than the counts imply, an
/// index past the positions, or a cluster that is empty, holds more than
/// kMaxClusterTriangles, runs past the indices or names a level past the
/// graph's. Allocates.
bool read_cluster_dag(const std::uint8_t *bytes, std::size_t size,
                      ClusterDag *out);

} // namespace engine::renderer
