// Implements simplify_triangles, declared in cluster_mesh.h: half-edge
// collapses in order of quadric error (Garland and Heckbert 1997), onto
// one of the edge's own vertices, so the simplified mesh reuses a subset
// of the original vertices and nothing needs moving.

#include "cluster_mesh.h"

#include <algorithm>
#include <array>
#include <cmath>
#include <iterator>
#include <utility>
#include <vector>

namespace engine::renderer::cluster_detail {

namespace {

/// A symmetric 4x4 error quadric, its upper triangle row by row, in double
/// precision so sums of many planes stay exact enough to order collapses
/// the same way everywhere.
struct Quadric final {
  std::array<double, 10> q{};

  void add(const Quadric &o) noexcept {
    for (std::size_t i = 0U; i < q.size(); ++i) {
      q[i] += o.q[i];
    }
  }

  /// The sum of squared distances from `p` to every plane added.
  double evaluate(const math::Vec3 &p) const noexcept {
    const double x = p.x;
    const double y = p.y;
    const double z = p.z;
    return (q[0] * x * x) + (2.0 * q[1] * x * y) + (2.0 * q[2] * x * z) +
           (2.0 * q[3] * x) + (q[4] * y * y) + (2.0 * q[5] * y * z) +
           (2.0 * q[6] * y) + (q[7] * z * z) + (2.0 * q[8] * z) + q[9];
  }
};

Quadric plane_quadric(double a, double b, double c, double d) noexcept {
  Quadric quadric;
  quadric.q = {a * a, a * b, a * c, a * d, b * b,
               b * c, b * d, c * c, c * d, d * d};
  return quadric;
}

/// The local mesh being simplified.
struct Mesh final {
  const math::Vec3 *positions = nullptr;
  std::vector<std::uint32_t> globalOf{};
  std::vector<std::array<std::uint32_t, 3>> triangles{};
  std::vector<bool> triangleAlive{};
  std::vector<std::vector<std::uint32_t>> incident{};
  std::vector<Quadric> quadrics{};
  std::vector<bool> locked{};
  std::vector<bool> vertexAlive{};
  std::vector<std::uint32_t> version{};
  std::size_t aliveTriangles = 0U;

  const math::Vec3 &position(std::uint32_t local) const noexcept {
    return positions[globalOf[local]];
  }
};

/// A candidate collapse of `from` onto `to`, valid while both vertices'
/// versions are those it was made with.
struct Collapse final {
  double cost = 0.0;
  std::uint32_t from = 0U;
  std::uint32_t to = 0U;
  std::uint32_t fromVersion = 0U;
  std::uint32_t toVersion = 0U;
};

/// Min-heap order: cheapest first, then lowest vertices, so the order is
/// total and the same on every platform.
bool after(const Collapse &a, const Collapse &b) noexcept {
  if (a.cost != b.cost) {
    return a.cost > b.cost;
  }
  if (a.from != b.from) {
    return a.from > b.from;
  }
  return a.to > b.to;
}

std::uint32_t local_of(const Mesh &mesh, std::uint32_t global) noexcept {
  const auto it =
      std::lower_bound(mesh.globalOf.begin(), mesh.globalOf.end(), global);
  return static_cast<std::uint32_t>(it - mesh.globalOf.begin());
}

void add_plane(Mesh &mesh, const std::array<std::uint32_t, 3> &tri) {
  const math::Vec3 &p0 = mesh.position(tri[0]);
  const math::Vec3 n =
      math::cross(math::sub(mesh.position(tri[1]), p0), math::sub(mesh.position(tri[2]), p0));
  const double length = std::sqrt(static_cast<double>(math::dot(n, n)));
  if (length <= 0.0) {
    return;
  }
  const double a = n.x / length;
  const double b = n.y / length;
  const double c = n.z / length;
  const double d = -((a * p0.x) + (b * p0.y) + (c * p0.z));
  const Quadric plane = plane_quadric(a, b, c, d);
  for (const std::uint32_t v : tri) {
    mesh.quadrics[v].add(plane);
  }
}

Mesh build_mesh(const math::Vec3 *positions,
                const std::vector<std::uint32_t> &indices,
                const std::vector<bool> &locked) {
  Mesh mesh;
  mesh.positions = positions;
  mesh.globalOf = indices;
  std::sort(mesh.globalOf.begin(), mesh.globalOf.end());
  mesh.globalOf.erase(std::unique(mesh.globalOf.begin(), mesh.globalOf.end()),
                      mesh.globalOf.end());
  const std::size_t vertexCount = mesh.globalOf.size();
  mesh.incident.resize(vertexCount);
  mesh.quadrics.resize(vertexCount);
  mesh.vertexAlive.assign(vertexCount, true);
  mesh.version.assign(vertexCount, 0U);
  mesh.locked.resize(vertexCount);
  for (std::size_t v = 0U; v < vertexCount; ++v) {
    mesh.locked[v] = locked[mesh.globalOf[v]];
  }
  for (std::size_t i = 0U; i + 2U < indices.size(); i += 3U) {
    const std::array<std::uint32_t, 3> tri{local_of(mesh, indices[i]),
                                           local_of(mesh, indices[i + 1U]),
                                           local_of(mesh, indices[i + 2U])};
    const auto t = static_cast<std::uint32_t>(mesh.triangles.size());
    mesh.triangles.push_back(tri);
    for (const std::uint32_t v : tri) {
      mesh.incident[v].push_back(t);
    }
    add_plane(mesh, tri);
  }
  mesh.triangleAlive.assign(mesh.triangles.size(), true);
  mesh.aliveTriangles = mesh.triangles.size();
  return mesh;
}

bool contains(const std::array<std::uint32_t, 3> &tri,
              std::uint32_t v) noexcept {
  return (tri[0] == v) || (tri[1] == v) || (tri[2] == v);
}

/// The vertices sharing a live triangle with `v`, ascending.
std::vector<std::uint32_t> neighbours_of(const Mesh &mesh, std::uint32_t v) {
  std::vector<std::uint32_t> out;
  for (const std::uint32_t t : mesh.incident[v]) {
    for (const std::uint32_t w : mesh.triangles[t]) {
      if (w != v) {
        out.push_back(w);
      }
    }
  }
  std::sort(out.begin(), out.end());
  out.erase(std::unique(out.begin(), out.end()), out.end());
  return out;
}

void push_candidates(const Mesh &mesh, std::uint32_t v,
                     std::vector<Collapse> &heap) {
  for (const std::uint32_t w : neighbours_of(mesh, v)) {
    for (const auto &[from, to] : {std::pair{v, w}, std::pair{w, v}}) {
      if (mesh.locked[from]) {
        continue;
      }
      Quadric sum = mesh.quadrics[from];
      sum.add(mesh.quadrics[to]);
      heap.push_back(Collapse{std::max(sum.evaluate(mesh.position(to)), 0.0),
                              from, to, mesh.version[from],
                              mesh.version[to]});
      std::push_heap(heap.begin(), heap.end(), after);
    }
  }
}

/// A cosine of 0.25 (about 75 degrees), not the bare 90-degree test,
/// bounds how far one collapse may turn a triangle: a sliver nearly
/// straight along a group's locked border passes the bare test from both
/// groups at once, and the two copies then fold over one another (the
/// same bound meshoptimizer's simplifier uses).
constexpr double kMaxTurnCosine = 0.25;

math::Vec3 face_normal(const std::array<math::Vec3, 3> &p) noexcept {
  return math::cross(math::sub(p[1], p[0]), math::sub(p[2], p[0]));
}

bool turns_over(const std::array<math::Vec3, 3> &before,
                const std::array<math::Vec3, 3> &after) noexcept {
  const math::Vec3 n0 = face_normal(before);
  const math::Vec3 n1 = face_normal(after);
  const double along = static_cast<double>(math::dot(n0, n1));
  const double scale = std::sqrt(static_cast<double>(math::dot(n0, n0)) *
                                 static_cast<double>(math::dot(n1, n1)));
  return (scale <= 0.0) || (along <= kMaxTurnCosine * scale);
}

/// Whether collapsing `c.from` onto `c.to` keeps the surface a manifold
/// with no triangle turned over: the edge exists, the two vertices share
/// no neighbours but the edge's own opposite corners, and every triangle
/// that moves keeps some area and turns by less than kMaxTurnCosine.
bool collapse_allowed(const Mesh &mesh, const Collapse &c) {
  std::size_t edgeTriangles = 0U;
  for (const std::uint32_t t : mesh.incident[c.from]) {
    edgeTriangles += contains(mesh.triangles[t], c.to) ? 1U : 0U;
  }
  const auto a = neighbours_of(mesh, c.from);
  const auto b = neighbours_of(mesh, c.to);
  std::vector<std::uint32_t> common;
  std::set_intersection(a.begin(), a.end(), b.begin(), b.end(),
                        std::back_inserter(common));
  if ((edgeTriangles == 0U) || (common.size() != edgeTriangles)) {
    return false;
  }
  for (const std::uint32_t t : mesh.incident[c.from]) {
    const auto &tri = mesh.triangles[t];
    if (contains(tri, c.to)) {
      continue;
    }
    std::array<math::Vec3, 3> before{};
    std::array<math::Vec3, 3> after{};
    for (int k = 0; k < 3; ++k) {
      before[k] = mesh.position(tri[k]);
      after[k] = mesh.position((tri[k] == c.from) ? c.to : tri[k]);
    }
    if (turns_over(before, after)) {
      return false;
    }
  }
  return true;
}

void remove_incident(Mesh &mesh, std::uint32_t v, std::uint32_t t) {
  auto &list = mesh.incident[v];
  list.erase(std::remove(list.begin(), list.end(), t), list.end());
}

/// Retires triangle `t`, which the collapse of `from` takes with it, from
/// its other corners' incidence.
void remove_triangle(Mesh &mesh, std::uint32_t t, std::uint32_t from) {
  mesh.triangleAlive[t] = false;
  --mesh.aliveTriangles;
  for (const std::uint32_t v : mesh.triangles[t]) {
    if (v != from) {
      remove_incident(mesh, v, t);
    }
  }
}

void apply_collapse(Mesh &mesh, const Collapse &c) {
  const std::vector<std::uint32_t> moving = mesh.incident[c.from];
  for (const std::uint32_t t : moving) {
    auto &tri = mesh.triangles[t];
    if (contains(tri, c.to)) {
      remove_triangle(mesh, t, c.from);
      continue;
    }
    std::replace(tri.begin(), tri.end(), c.from, c.to);
    mesh.incident[c.to].push_back(t);
  }
  mesh.incident[c.from].clear();
  mesh.vertexAlive[c.from] = false;
  mesh.quadrics[c.to].add(mesh.quadrics[c.from]);
  ++mesh.version[c.from];
  ++mesh.version[c.to];
}

bool current(const Mesh &mesh, const Collapse &c) noexcept {
  return mesh.vertexAlive[c.from] && mesh.vertexAlive[c.to] &&
         (mesh.version[c.from] == c.fromVersion) &&
         (mesh.version[c.to] == c.toVersion);
}

} // namespace

SimplifiedTriangles simplify_triangles(const math::Vec3 *positions,
                                       const std::vector<std::uint32_t> &indices,
                                       const std::vector<bool> &locked,
                                       std::size_t targetTriangles) {
  Mesh mesh = build_mesh(positions, indices, locked);
  std::vector<Collapse> heap;
  for (std::uint32_t v = 0U; v < mesh.globalOf.size(); ++v) {
    push_candidates(mesh, v, heap);
  }
  double worst = 0.0;
  while ((mesh.aliveTriangles > targetTriangles) && !heap.empty()) {
    std::pop_heap(heap.begin(), heap.end(), after);
    const Collapse c = heap.back();
    heap.pop_back();
    if (!current(mesh, c) || !collapse_allowed(mesh, c)) {
      continue;
    }
    apply_collapse(mesh, c);
    worst = std::max(worst, c.cost);
    push_candidates(mesh, c.to, heap);
  }
  SimplifiedTriangles out;
  out.error = static_cast<float>(std::sqrt(worst));
  for (std::size_t t = 0U; t < mesh.triangles.size(); ++t) {
    if (mesh.triangleAlive[t]) {
      for (const std::uint32_t v : mesh.triangles[t]) {
        out.indices.push_back(mesh.globalOf[v]);
      }
    }
  }
  return out;
}

} // namespace engine::renderer::cluster_detail
