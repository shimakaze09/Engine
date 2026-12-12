// Implements partition_graph and partition_triangles, declared in
// cluster_mesh.h: recursive bisection into parts of as near equal a size
// as the count allows, each half grown over the graph's edges nearest
// first from the node farthest from the set's centre, so every part is
// compact and none is a leftover sliver.

#include "cluster_mesh.h"

#include <algorithm>
#include <functional>
#include <queue>
#include <utility>

namespace engine::renderer::cluster_detail {

namespace {

/// The state every bisection shares: each node's stamp, which names the
/// set it belongs to now, or that a growth queued or took it.
struct Bisector final {
  const PartitionGraph &graph;
  std::vector<std::uint32_t> mark{};
  std::uint32_t stamp = 0U;
  std::vector<std::vector<std::uint32_t>> parts{};
};

using Entry = std::pair<float, std::uint32_t>;
using NearestFirst =
    std::priority_queue<Entry, std::vector<Entry>, std::greater<>>;

float distance_sq(const Bisector &b, std::uint32_t node,
                  const math::Vec3 &point) noexcept {
  return math::length_sq(math::sub(b.graph.centres[node], point));
}

/// The node of `nodes` farthest from their mean, the lowest on a tie.
std::uint32_t extreme_node(const Bisector &b,
                           const std::vector<std::uint32_t> &nodes) noexcept {
  math::Vec3 sum{};
  for (const std::uint32_t n : nodes) {
    sum = math::add(sum, b.graph.centres[n]);
  }
  const math::Vec3 mean = math::div(sum, static_cast<float>(nodes.size()));
  std::uint32_t best = nodes.front();
  float bestDistance = -1.0F;
  for (const std::uint32_t n : nodes) {
    const float d = distance_sq(b, n, mean);
    if (d > bestDistance) {
      best = n;
      bestDistance = d;
    }
  }
  return best;
}

/// The node of `nodes` still stamped `available` nearest `origin`, the
/// lowest on a tie; growth restarts there when its frontier runs dry on a
/// set the graph's edges do not join.
std::uint32_t nearest_available(const Bisector &b,
                                const std::vector<std::uint32_t> &nodes,
                                const math::Vec3 &origin,
                                std::uint32_t available) noexcept {
  std::uint32_t best = nodes.front();
  float bestDistance = -1.0F;
  for (const std::uint32_t n : nodes) {
    const float d = distance_sq(b, n, origin);
    if ((b.mark[n] == available) &&
        ((bestDistance < 0.0F) || (d < bestDistance))) {
      best = n;
      bestDistance = d;
    }
  }
  return best;
}

/// Takes `count` of `nodes` (all stamped `available`), grown over edges
/// nearest `seed` first, and stamps them with the stamp it returns.
std::uint32_t grow_half(Bisector &b, const std::vector<std::uint32_t> &nodes,
                        std::uint32_t seed, std::size_t count,
                        std::uint32_t available) {
  const std::uint32_t queued = ++b.stamp;
  const std::uint32_t taken = ++b.stamp;
  const math::Vec3 origin = b.graph.centres[seed];
  const Adjacency &edges = b.graph.edges;
  NearestFirst frontier;
  for (std::size_t grown = 0U; grown < count; ++grown) {
    if (frontier.empty()) {
      const std::uint32_t start =
          nearest_available(b, nodes, origin, available);
      frontier.emplace(distance_sq(b, start, origin), start);
    }
    const std::uint32_t n = frontier.top().second;
    frontier.pop();
    b.mark[n] = taken;
    for (std::uint32_t k = edges.offsets[n]; k < edges.offsets[n + 1U]; ++k) {
      const std::uint32_t m = edges.neighbours[k];
      if (b.mark[m] == available) {
        b.mark[m] = queued;
        frontier.emplace(distance_sq(b, m, origin), m);
      }
    }
  }
  return taken;
}

/// Cuts `nodes` (ascending) into `parts` parts, the first half owed its
/// share of the nodes rounded down, so no part outgrows the size the
/// caller divided by.
void bisect(Bisector &b, std::vector<std::uint32_t> nodes,
            std::uint32_t parts) {
  if (parts <= 1U) {
    b.parts.push_back(std::move(nodes));
    return;
  }
  const std::uint32_t firstParts = parts / 2U;
  const std::size_t firstCount = nodes.size() * firstParts / parts;
  const std::uint32_t available = ++b.stamp;
  for (const std::uint32_t n : nodes) {
    b.mark[n] = available;
  }
  const std::uint32_t taken =
      grow_half(b, nodes, extreme_node(b, nodes), firstCount, available);
  std::vector<std::uint32_t> first;
  std::vector<std::uint32_t> second;
  for (const std::uint32_t n : nodes) {
    ((b.mark[n] == taken) ? first : second).push_back(n);
  }
  bisect(b, std::move(first), firstParts);
  bisect(b, std::move(second), parts - firstParts);
}

} // namespace

std::vector<std::vector<std::uint32_t>>
partition_graph(const PartitionGraph &graph, std::uint32_t maxPart) {
  const auto count = static_cast<std::uint32_t>(graph.centres.size());
  if ((count == 0U) || (maxPart == 0U)) {
    return {};
  }
  Bisector b{graph, std::vector<std::uint32_t>(count, 0U), 0U, {}};
  std::vector<std::uint32_t> nodes(count);
  for (std::uint32_t n = 0U; n < count; ++n) {
    nodes[n] = n;
  }
  bisect(b, std::move(nodes), (count + maxPart - 1U) / maxPart);
  return std::move(b.parts);
}

std::vector<std::vector<std::uint32_t>>
partition_triangles(const TriangleSoup &soup, std::uint32_t maxTriangles) {
  PartitionGraph graph;
  graph.edges = build_triangle_adjacency(soup);
  graph.centres.reserve(soup.triangleCount);
  for (std::size_t t = 0U; t < soup.triangleCount; ++t) {
    const std::uint32_t *tri = soup.indices + (t * 3U);
    graph.centres.push_back(math::div(
        math::add(math::add(soup.positions[tri[0]], soup.positions[tri[1]]),
                  soup.positions[tri[2]]),
        3.0F));
  }
  return partition_graph(graph, maxTriangles);
}

} // namespace engine::renderer::cluster_detail
