// Implements group_clusters, declared in cluster_mesh.h: the clusters as
// a graph joined where they share an edge, cut by partition_graph, so
// each group is compact and its outer boundary, which its simplification
// must keep, short.

#include "cluster_mesh.h"

#include <algorithm>
#include <utility>
#include <vector>

namespace engine::renderer::cluster_detail {

namespace {

/// Clusters joined where their triangles share an edge, each pair once.
Adjacency cluster_edges(const Adjacency &triangles,
                        const std::vector<std::uint32_t> &clusterOf,
                        std::uint32_t clusterCount) {
  std::vector<std::pair<std::uint32_t, std::uint32_t>> pairs;
  for (std::size_t t = 0U; t < clusterOf.size(); ++t) {
    for (std::uint32_t k = triangles.offsets[t];
         k < triangles.offsets[t + 1U]; ++k) {
      const std::uint32_t a = clusterOf[t];
      const std::uint32_t b = clusterOf[triangles.neighbours[k]];
      if (a != b) {
        pairs.emplace_back(a, b);
      }
    }
  }
  std::sort(pairs.begin(), pairs.end());
  pairs.erase(std::unique(pairs.begin(), pairs.end()), pairs.end());
  Adjacency edges;
  edges.offsets.assign(clusterCount + 1U, 0U);
  for (const auto &[a, b] : pairs) {
    edges.neighbours.push_back(b);
    ++edges.offsets[a + 1U];
  }
  for (std::uint32_t c = 0U; c < clusterCount; ++c) {
    edges.offsets[c + 1U] += edges.offsets[c];
  }
  return edges;
}

} // namespace

std::vector<std::vector<std::uint32_t>>
group_clusters(const TriangleSoup &soup, const Adjacency &adjacency,
               const std::vector<std::uint32_t> &clusterOfTriangle,
               std::uint32_t clusterCount, std::uint32_t maxClusters) {
  PartitionGraph graph;
  graph.edges = cluster_edges(adjacency, clusterOfTriangle, clusterCount);
  graph.centres.assign(clusterCount, math::Vec3{});
  std::vector<float> corners(clusterCount, 0.0F);
  for (std::size_t t = 0U; t < soup.triangleCount; ++t) {
    const std::uint32_t *tri = soup.indices + (t * 3U);
    const std::uint32_t c = clusterOfTriangle[t];
    for (int corner = 0; corner < 3; ++corner) {
      graph.centres[c] =
          math::add(graph.centres[c], soup.positions[tri[corner]]);
    }
    corners[c] += 3.0F;
  }
  for (std::uint32_t c = 0U; c < clusterCount; ++c) {
    graph.centres[c] = math::div(graph.centres[c], corners[c]);
  }
  return partition_graph(graph, maxClusters);
}

} // namespace engine::renderer::cluster_detail
