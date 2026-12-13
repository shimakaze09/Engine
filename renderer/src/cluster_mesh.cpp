// Implements the cluster DAG builder's shared mesh plumbing declared in
// cluster_mesh.h: edge adjacency and bounding spheres.

#include "cluster_mesh.h"

#include <algorithm>
#include <cmath>
#include <utility>
#include <vector>

namespace engine::renderer::cluster_detail {

namespace {

/// An undirected edge, its smaller vertex first, and a triangle it
/// borders.
struct EdgeEntry final {
  std::uint32_t a = 0U;
  std::uint32_t b = 0U;
  std::uint32_t triangle = 0U;
};

bool edge_before(const EdgeEntry &x, const EdgeEntry &y) noexcept {
  if (x.a != y.a) {
    return x.a < y.a;
  }
  if (x.b != y.b) {
    return x.b < y.b;
  }
  return x.triangle < y.triangle;
}

std::vector<EdgeEntry> sorted_edges(const TriangleSoup &soup) {
  std::vector<EdgeEntry> edges;
  edges.reserve(soup.triangleCount * 3U);
  for (std::size_t t = 0U; t < soup.triangleCount; ++t) {
    const std::uint32_t *tri = soup.indices + (t * 3U);
    for (int corner = 0; corner < 3; ++corner) {
      const std::uint32_t u = tri[corner];
      const std::uint32_t v = tri[(corner + 1) % 3];
      edges.push_back(EdgeEntry{std::min(u, v), std::max(u, v),
                                static_cast<std::uint32_t>(t)});
    }
  }
  std::sort(edges.begin(), edges.end(), edge_before);
  return edges;
}

/// Every pair of triangles that border one edge, both ways round.
std::vector<std::pair<std::uint32_t, std::uint32_t>>
neighbour_pairs(const std::vector<EdgeEntry> &edges) {
  std::vector<std::pair<std::uint32_t, std::uint32_t>> pairs;
  std::size_t run = 0U;
  while (run < edges.size()) {
    std::size_t end = run + 1U;
    while ((end < edges.size()) && (edges[end].a == edges[run].a) &&
           (edges[end].b == edges[run].b)) {
      ++end;
    }
    // Every ordered pair of distinct triangles bordering the run's edge.
    for (std::size_t k = 0U; k < (end - run) * (end - run); ++k) {
      const std::uint32_t a = edges[run + (k / (end - run))].triangle;
      const std::uint32_t b = edges[run + (k % (end - run))].triangle;
      if (a != b) {
        pairs.emplace_back(a, b);
      }
    }
    run = end;
  }
  std::sort(pairs.begin(), pairs.end());
  pairs.erase(std::unique(pairs.begin(), pairs.end()), pairs.end());
  return pairs;
}

/// The point of `points[ids]` farthest from `from`, the first on a tie.
std::uint32_t farthest(const math::Vec3 *points, const std::uint32_t *ids,
                       std::size_t count, const math::Vec3 &from) noexcept {
  std::uint32_t best = ids[0];
  float bestDistance = -1.0F;
  for (std::size_t i = 0U; i < count; ++i) {
    const float d = math::distance(points[ids[i]], from);
    if (d > bestDistance) {
      bestDistance = d;
      best = ids[i];
    }
  }
  return best;
}

} // namespace

Adjacency build_triangle_adjacency(const TriangleSoup &soup) {
  const auto pairs = neighbour_pairs(sorted_edges(soup));
  Adjacency adjacency;
  adjacency.offsets.assign(soup.triangleCount + 1U, 0U);
  for (const auto &pair : pairs) {
    ++adjacency.offsets[pair.first + 1U];
  }
  for (std::size_t t = 0U; t < soup.triangleCount; ++t) {
    adjacency.offsets[t + 1U] += adjacency.offsets[t];
  }
  adjacency.neighbours.reserve(pairs.size());
  for (const auto &pair : pairs) {
    adjacency.neighbours.push_back(pair.second);
  }
  return adjacency;
}

void bounding_sphere(const math::Vec3 *points, const std::uint32_t *ids,
                     std::size_t count, math::Vec3 *outCenter,
                     float *outRadius) noexcept {
  *outCenter = math::Vec3(0.0F, 0.0F, 0.0F);
  *outRadius = 0.0F;
  if (count == 0U) {
    return;
  }
  const math::Vec3 a = points[farthest(points, ids, count, points[ids[0]])];
  const math::Vec3 b = points[farthest(points, ids, count, a)];
  math::Vec3 center = math::lerp(a, b, 0.5F);
  float radius = math::distance(a, b) * 0.5F;
  for (std::size_t i = 0U; i < count; ++i) {
    const math::Vec3 &p = points[ids[i]];
    const float d = math::distance(p, center);
    if (d > radius) {
      // Grow just enough to hold p, moving the centre toward it.
      const float grown = (radius + d) * 0.5F;
      const float shift = (grown - radius) / d;
      center = math::lerp(center, p, shift);
      radius = grown;
    }
  }
  // The growth rounds; the radius is the farthest point's distance, so
  // every point is inside however the arithmetic rounded.
  float exact = 0.0F;
  for (std::size_t i = 0U; i < count; ++i) {
    exact = std::max(exact, math::distance(points[ids[i]], center));
  }
  *outCenter = center;
  *outRadius = exact;
}

} // namespace engine::renderer::cluster_detail
