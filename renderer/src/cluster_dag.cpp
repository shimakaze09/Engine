// Implements the cluster DAG declared in engine/renderer/cluster_dag.h:
// the level-by-level build over cluster_mesh.h's steps and the selection
// a view makes. The cooked byte form is cluster_dag_io.cpp's.

#include "engine/renderer/cluster_dag.h"

#include "cluster_mesh.h"

#include <algorithm>
#include <cmath>
#include <initializer_list>
#include <limits>
#include <utility>
#include <vector>

namespace engine::renderer {

namespace {

using cluster_detail::TriangleSoup;

/// A group whose simplification keeps more than this share of its
/// triangles has nothing left to give as grouped; its clusters stay in
/// the cut for the next pass.
constexpr float kMinReduction = 0.85F;
constexpr std::uint32_t kNone = std::numeric_limits<std::uint32_t>::max();

/// The triangles of `mesh`, without those naming one vertex twice;
/// false for an index past `vertexCount` or a position that is not finite.
bool clean_triangles(const math::Vec3 *positions, std::size_t vertexCount,
                     const std::uint32_t *indices, std::size_t indexCount,
                     std::vector<std::uint32_t> *out) {
  for (std::size_t v = 0U; v < vertexCount; ++v) {
    if (!std::isfinite(positions[v].x) || !std::isfinite(positions[v].y) ||
        !std::isfinite(positions[v].z)) {
      return false;
    }
  }
  for (std::size_t i = 0U; i < indexCount; i += 3U) {
    const std::uint32_t a = indices[i];
    const std::uint32_t b = indices[i + 1U];
    const std::uint32_t c = indices[i + 2U];
    if ((a >= vertexCount) || (b >= vertexCount) || (c >= vertexCount)) {
      return false;
    }
    if ((a != b) && (b != c) && (a != c)) {
      out->insert(out->end(), {a, b, c});
    }
  }
  return true;
}

/// Appends a cluster of `triangles` (indices into `source`, three each) to
/// `dag` at `level` with `self` as its level of detail; returns its index.
std::uint32_t append_cluster(ClusterDag &dag, const std::uint32_t *source,
                             const std::vector<std::uint32_t> &triangles,
                             std::uint32_t level, const ClusterLod &self) {
  ClusterDagCluster cluster{};
  cluster.firstIndex = static_cast<std::uint32_t>(dag.indices.size());
  cluster.triangleCount = static_cast<std::uint32_t>(triangles.size());
  cluster.level = level;
  for (const std::uint32_t t : triangles) {
    dag.indices.insert(dag.indices.end(),
                       {source[t * 3U], source[(t * 3U) + 1U],
                        source[(t * 3U) + 2U]});
  }
  cluster_detail::bounding_sphere(
      dag.positions.data(), dag.indices.data() + cluster.firstIndex,
      static_cast<std::size_t>(cluster.triangleCount) * 3U,
      &cluster.boundsCenter, &cluster.boundsRadius);
  cluster.self = self;
  if (level == 0U) {
    cluster.self.center = cluster.boundsCenter;
    cluster.self.radius = cluster.boundsRadius;
    cluster.self.error = 0.0F;
  }
  cluster.parent.error = std::numeric_limits<float>::infinity();
  dag.clusters.push_back(cluster);
  return static_cast<std::uint32_t>(dag.clusters.size() - 1U);
}

/// Clusters `triangleList` (a triangle list) at `level` with `self` and
/// appends them; returns their indices.
std::vector<std::uint32_t> append_partition(
    ClusterDag &dag, const std::vector<std::uint32_t> &triangleList,
    std::uint32_t level, const ClusterLod &self) {
  const TriangleSoup soup{dag.positions.data(), triangleList.data(),
                          triangleList.size() / 3U};
  std::vector<std::uint32_t> made;
  for (const auto &cluster :
       cluster_detail::partition_triangles(soup, kMaxClusterTriangles)) {
    made.push_back(
        append_cluster(dag, triangleList.data(), cluster, level, self));
  }
  return made;
}

/// One level of the build: its clusters' triangles as one list, and each
/// triangle's cluster (a position in `clusters`).
struct Level final {
  std::vector<std::uint32_t> clusters{};
  std::vector<std::uint32_t> triangles{};
  std::vector<std::uint32_t> clusterOf{};
};

Level gather_level(const ClusterDag &dag,
                   const std::vector<std::uint32_t> &clusters) {
  Level level;
  level.clusters = clusters;
  for (std::uint32_t i = 0U; i < clusters.size(); ++i) {
    const ClusterDagCluster &c = dag.clusters[clusters[i]];
    level.triangles.insert(
        level.triangles.end(), dag.indices.begin() + c.firstIndex,
        dag.indices.begin() + c.firstIndex + (c.triangleCount * 3U));
    level.clusterOf.insert(level.clusterOf.end(), c.triangleCount, i);
  }
  return level;
}

/// Vertices no group may move: those used by more than one group, and
/// those on an edge only one triangle of the level borders.
std::vector<bool> locked_vertices(const ClusterDag &dag, const Level &level,
                                  const std::vector<std::uint32_t> &groupOf) {
  std::vector<bool> locked(dag.positions.size(), false);
  std::vector<std::uint32_t> owner(dag.positions.size(), kNone);
  for (std::size_t i = 0U; i < level.triangles.size(); ++i) {
    const std::uint32_t v = level.triangles[i];
    const std::uint32_t g = groupOf[level.clusterOf[i / 3U]];
    locked[v] = locked[v] || ((owner[v] != kNone) && (owner[v] != g));
    owner[v] = g;
  }
  std::vector<std::pair<std::uint32_t, std::uint32_t>> edges;
  for (std::size_t i = 0U; i < level.triangles.size(); i += 3U) {
    for (int k = 0; k < 3; ++k) {
      const std::uint32_t a = level.triangles[i + k];
      const std::uint32_t b = level.triangles[i + ((k + 1) % 3)];
      edges.emplace_back(std::min(a, b), std::max(a, b));
    }
  }
  std::sort(edges.begin(), edges.end());
  for (std::size_t i = 0U; i < edges.size(); ++i) {
    const bool single = ((i == 0U) || (edges[i] != edges[i - 1U])) &&
                        ((i + 1U == edges.size()) || (edges[i] != edges[i + 1U]));
    if (single) {
      locked[edges[i].first] = true;
      locked[edges[i].second] = true;
    }
  }
  return locked;
}

/// The smallest sphere about `a` and `b`'s line that holds both, with the
/// larger of their errors.
ClusterLod merge_lods(const ClusterLod &a, const ClusterLod &b) noexcept {
  ClusterLod out = a;
  out.error = std::max(a.error, b.error);
  const float d = math::distance(a.center, b.center);
  if (d + b.radius <= a.radius) {
    return out;
  }
  if (d + a.radius <= b.radius) {
    out.center = b.center;
    out.radius = b.radius;
    return out;
  }
  const float radius = (d + a.radius + b.radius) * 0.5F;
  const float shift = (radius - a.radius) / d;
  out.center = math::lerp(a.center, b.center, shift);
  out.radius = radius;
  return out;
}

/// What simplifying one group made: its level of detail and triangles.
struct GroupResult final {
  ClusterLod lod{};
  std::vector<std::uint32_t> triangles{};
  bool reduced = false;
};

GroupResult simplify_group(const ClusterDag &dag, const Level &level,
                           const std::vector<std::uint32_t> &members,
                           const std::vector<bool> &locked) {
  GroupResult result;
  std::vector<std::uint32_t> triangles;
  for (const std::uint32_t m : members) {
    const ClusterDagCluster &c = dag.clusters[level.clusters[m]];
    triangles.insert(triangles.end(), dag.indices.begin() + c.firstIndex,
                     dag.indices.begin() + c.firstIndex +
                         (c.triangleCount * 3U));
    result.lod = (m == members.front())
                     ? c.self
                     : merge_lods(result.lod, c.self);
  }
  const std::size_t count = triangles.size() / 3U;
  auto simplified = cluster_detail::simplify_triangles(
      dag.positions.data(), triangles, locked, count / 2U);
  result.reduced =
      static_cast<float>(simplified.indices.size() / 3U) <=
      kMinReduction * static_cast<float>(count);
  result.lod.error = std::max(result.lod.error, simplified.error);
  result.triangles = std::move(simplified.indices);
  return result;
}

/// The cut the next pass groups, and whether the pass that made it
/// reduced anything.
struct NextLevel final {
  std::vector<std::uint32_t> clusters{};
  bool reduced = false;
};

/// One pass over the cut `current`: each group that reduces is replaced
/// by its simplified clusters, made at `level`; a group that does not
/// leaves its clusters in the cut, so the next pass groups them with
/// other neighbours and other locked borders.
NextLevel build_next_level(ClusterDag &dag,
                           const std::vector<std::uint32_t> &current,
                           std::uint32_t level, std::uint32_t *groupCounter) {
  const Level gathered = gather_level(dag, current);
  const TriangleSoup soup{dag.positions.data(), gathered.triangles.data(),
                          gathered.triangles.size() / 3U};
  const auto groups = cluster_detail::group_clusters(
      soup, cluster_detail::build_triangle_adjacency(soup), gathered.clusterOf,
      static_cast<std::uint32_t>(current.size()), kMaxGroupClusters);
  std::vector<std::uint32_t> groupOf(current.size(), kNone);
  for (std::uint32_t g = 0U; g < groups.size(); ++g) {
    for (const std::uint32_t m : groups[g]) {
      groupOf[m] = g;
    }
  }
  const std::vector<bool> locked = locked_vertices(dag, gathered, groupOf);
  NextLevel next;
  for (const auto &members : groups) {
    GroupResult result = simplify_group(dag, gathered, members, locked);
    if (!result.reduced) {
      for (const std::uint32_t m : members) {
        next.clusters.push_back(current[m]);
      }
      continue;
    }
    for (const std::uint32_t m : members) {
      dag.clusters[current[m]].group = *groupCounter;
      dag.clusters[current[m]].parent = result.lod;
    }
    ++*groupCounter;
    const auto made = append_partition(dag, result.triangles, level, result.lod);
    next.clusters.insert(next.clusters.end(), made.begin(), made.end());
    next.reduced = true;
  }
  return next;
}

} // namespace

ClusterDagError build_cluster_dag(const math::Vec3 *positions,
                                  std::size_t vertexCount,
                                  const std::uint32_t *indices,
                                  std::size_t indexCount, ClusterDag *out) {
  if ((out == nullptr) || (positions == nullptr) || (indices == nullptr) ||
      (indexCount == 0U) || ((indexCount % 3U) != 0U)) {
    return ClusterDagError::EmptyMesh;
  }
  std::vector<std::uint32_t> triangles;
  if (!clean_triangles(positions, vertexCount, indices, indexCount,
                       &triangles)) {
    return ClusterDagError::InvalidMesh;
  }
  if (triangles.empty()) {
    return ClusterDagError::EmptyMesh;
  }
  ClusterDag dag;
  dag.positions.assign(positions, positions + vertexCount);
  std::vector<std::uint32_t> current =
      append_partition(dag, triangles, 0U, ClusterLod{});
  std::uint32_t level = 0U;
  std::uint32_t groupCounter = 0U;
  // Every pass that reduces a group takes at least 15% of that group's
  // triangles out of the cut, so the passes end.
  while (current.size() > 1U) {
    NextLevel next = build_next_level(dag, current, level + 1U, &groupCounter);
    if (!next.reduced) {
      break;
    }
    ++level;
    current = std::move(next.clusters);
  }
  dag.levelCount = level + 1U;
  *out = std::move(dag);
  return ClusterDagError::None;
}

float projected_cluster_error(const ClusterLod &lod, const math::Vec3 &eye,
                              float projectionScale) noexcept {
  if (lod.error <= 0.0F) {
    return 0.0F;
  }
  const float dx = lod.center.x - eye.x;
  const float dy = lod.center.y - eye.y;
  const float dz = lod.center.z - eye.z;
  const float d = std::sqrt((dx * dx) + (dy * dy) + (dz * dz)) - lod.radius;
  if (d <= 0.0F) {
    return std::numeric_limits<float>::infinity();
  }
  return lod.error / d * projectionScale;
}

void select_clusters(const ClusterDag &dag, const math::Vec3 &eye,
                     float projectionScale, float thresholdPixels,
                     std::vector<std::uint32_t> *outClusters) {
  if (outClusters == nullptr) {
    return;
  }
  for (std::uint32_t i = 0U; i < dag.clusters.size(); ++i) {
    const ClusterDagCluster &c = dag.clusters[i];
    if ((projected_cluster_error(c.self, eye, projectionScale) <=
         thresholdPixels) &&
        (projected_cluster_error(c.parent, eye, projectionScale) >
         thresholdPixels)) {
      outClusters->push_back(i);
    }
  }
}

} // namespace engine::renderer
