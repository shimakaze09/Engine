// Declares the mesh plumbing the cluster DAG builder's steps share
// (edge adjacency, bounding spheres, a balanced graph partition) and the
// three steps themselves: partitioning triangles into clusters, grouping
// clusters, and simplifying a group with its boundary locked. Internal to
// the renderer; the graph and its API are cluster_dag.h.

#pragma once

#include <cstddef>
#include <cstdint>
#include <vector>

#include "engine/math/vec3.h"

namespace engine::renderer::cluster_detail {

/// A triangle list over shared positions: three vertex indices per
/// triangle.
struct TriangleSoup final {
  const math::Vec3 *positions = nullptr;
  const std::uint32_t *indices = nullptr;
  std::size_t triangleCount = 0U;
};

/// The nodes joined to each node (triangles sharing an edge, clusters
/// sharing a triangle edge), as a compressed row table: node n's
/// neighbours are neighbours[offsets[n] .. offsets[n + 1]), in ascending
/// order, each once.
struct Adjacency final {
  std::vector<std::uint32_t> offsets{};
  std::vector<std::uint32_t> neighbours{};
};

/// The edge adjacency of `soup`. Deterministic; allocates.
Adjacency build_triangle_adjacency(const TriangleSoup &soup);

/// A sphere bounding `count` points `points[ids[i]]` (Ritter's method:
/// within a few percent of the smallest). Zero radius at the first point
/// for one point; zero everything for none.
void bounding_sphere(const math::Vec3 *points, const std::uint32_t *ids,
                     std::size_t count, math::Vec3 *outCenter,
                     float *outRadius) noexcept;

/// Nodes to cut into parts: each node's position and the edges joining
/// them.
struct PartitionGraph final {
  std::vector<math::Vec3> centres{};
  Adjacency edges{};
};

/// The nodes of `graph` cut into ceil(n / maxPart) parts of as near equal
/// a size as that allows, by recursive bisection: each half is grown over
/// the edges nearest first from the node farthest from its set's centre,
/// so every part is compact and connected where the graph is, and none is
/// a leftover sliver. Each part lists node indices, ascending; parts
/// follow one another through space. Empty for no nodes or a zero size.
/// Deterministic; allocates.
std::vector<std::vector<std::uint32_t>>
partition_graph(const PartitionGraph &graph, std::uint32_t maxPart);

/// The triangles of `soup` cut by partition_graph into clusters of at
/// most `maxTriangles`, the triangles joined where they share an edge.
std::vector<std::vector<std::uint32_t>>
partition_triangles(const TriangleSoup &soup, std::uint32_t maxTriangles);

/// The clusters cut by partition_graph into groups of at most
/// `maxClusters`, the clusters joined where their triangles share an edge
/// (`adjacency` is the triangles' of `soup`). `clusterOfTriangle` names
/// each triangle's cluster; `clusterCount` how many there are.
std::vector<std::vector<std::uint32_t>>
group_clusters(const TriangleSoup &soup, const Adjacency &adjacency,
               const std::vector<std::uint32_t> &clusterOfTriangle,
               std::uint32_t clusterCount, std::uint32_t maxClusters);

/// A simplified triangle list and how far its surface lies from the
/// original's, at most.
struct SimplifiedTriangles final {
  std::vector<std::uint32_t> indices{};
  float error = 0.0F;
};

/// Simplifies `indices` (a triangle list over `positions`) toward
/// `targetTriangles` by collapsing edges onto one of their own vertices in
/// order of quadric error (Garland and Heckbert 1997), never moving a
/// vertex `locked` names, never turning a triangle by more than about 75
/// degrees and never collapsing
/// an edge whose removal would make the surface non-manifold. The error is
/// the square root of the largest quadric cost taken, an upper bound on
/// the distance from any surviving vertex to the planes it absorbed.
/// Deterministic; allocates.
SimplifiedTriangles simplify_triangles(const math::Vec3 *positions,
                                       const std::vector<std::uint32_t> &indices,
                                       const std::vector<bool> &locked,
                                       std::size_t targetTriangles);

} // namespace engine::renderer::cluster_detail
