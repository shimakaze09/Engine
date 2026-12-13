// Verifies the cluster DAG builder (engine/renderer/cluster_dag.h) on a
// watertight icosphere and an open, rippled grid:
//
// - the finest level holds every input triangle exactly once, and no
//   cluster holds more than kMaxClusterTriangles;
// - the graph has several levels up to a few roots, and from any eye a
//   coarser threshold never selects more triangles;
// - the levels of detail nest: a cluster's parent error is at least its
//   own and its parent sphere holds its own, and every cluster of one
//   group shares one parent;
// - every view's selection is a crack-free cut: on the sphere every edge
//   of the selected triangles is shared by exactly two of them, on the
//   grid the outline is the mesh's own and every inner edge is shared by
//   two; a zero threshold selects the full mesh and an infinite one the
//   roots;
// - the build is deterministic, its cooked bytes the same every time and
//   on every platform (a hash of them is held here), and the cooked form
//   round-trips and refuses a wrong magic, version, size, index, cluster
//   size or level, leaving the destination unchanged;
// - an empty, malformed or non-finite mesh is refused.

#include "../test_harness.h"

#include "engine/core/hash.h"
#include "engine/renderer/cluster_dag.h"

#include <algorithm>
#include <cmath>
#include <cstdint>
#include <cstdio>
#include <initializer_list>
#include <limits>
#include <map>
#include <utility>
#include <vector>

namespace {

namespace rd = engine::renderer;
using engine::math::Vec3;

engine::tests::TestContext g_tests;

struct Mesh final {
  std::vector<Vec3> positions{};
  std::vector<std::uint32_t> indices{};
};

/// An icosphere: the icosahedron subdivided `levels` times, each new
/// vertex pushed onto the unit sphere; 20 * 4^levels triangles.
Mesh icosphere(int levels) {
  const float t = (1.0F + std::sqrt(5.0F)) * 0.5F;
  Mesh mesh;
  mesh.positions = {{-1, t, 0}, {1, t, 0},   {-1, -t, 0}, {1, -t, 0},
                    {0, -1, t}, {0, 1, t},   {0, -1, -t}, {0, 1, -t},
                    {t, 0, -1}, {t, 0, 1},   {-t, 0, -1}, {-t, 0, 1}};
  mesh.indices = {0, 11, 5,  0, 5,  1, 0, 1, 7, 0, 7,  10, 0, 10, 11,
                  1, 5,  9,  5, 11, 4, 11, 10, 2, 10, 7, 6, 7, 1,  8,
                  3, 9,  4,  3, 4,  2, 3, 2, 6, 3, 6,  8,  3, 8,  9,
                  4, 9,  5,  2, 4,  11, 6, 2, 10, 8, 6, 7, 9, 8,  1};
  for (Vec3 &p : mesh.positions) {
    p = engine::math::normalize(p);
  }
  for (int level = 0; level < levels; ++level) {
    std::map<std::pair<std::uint32_t, std::uint32_t>, std::uint32_t> mid;
    const auto midpoint = [&](std::uint32_t a, std::uint32_t b) {
      const auto key = std::make_pair(std::min(a, b), std::max(a, b));
      const auto found = mid.find(key);
      if (found != mid.end()) {
        return found->second;
      }
      mesh.positions.push_back(engine::math::normalize(engine::math::lerp(
          mesh.positions[a], mesh.positions[b], 0.5F)));
      const auto index = static_cast<std::uint32_t>(mesh.positions.size() - 1U);
      mid.emplace(key, index);
      return index;
    };
    std::vector<std::uint32_t> next;
    for (std::size_t i = 0U; i < mesh.indices.size(); i += 3U) {
      const std::uint32_t a = mesh.indices[i];
      const std::uint32_t b = mesh.indices[i + 1U];
      const std::uint32_t c = mesh.indices[i + 2U];
      const std::uint32_t ab = midpoint(a, b);
      const std::uint32_t bc = midpoint(b, c);
      const std::uint32_t ca = midpoint(c, a);
      next.insert(next.end(), {a, ab, ca, b, bc, ab, c, ca, bc, ab, bc, ca});
    }
    mesh.indices = std::move(next);
  }
  return mesh;
}

/// An open `n` x `n` grid of quads on y = 0, rippled in height.
Mesh rippled_grid(int n) {
  Mesh mesh;
  for (int z = 0; z <= n; ++z) {
    for (int x = 0; x <= n; ++x) {
      const float fx = static_cast<float>(x) / static_cast<float>(n);
      const float fz = static_cast<float>(z) / static_cast<float>(n);
      mesh.positions.emplace_back(fx * 10.0F,
                                  0.3F * std::sin(fx * 12.0F) *
                                      std::cos(fz * 9.0F),
                                  fz * 10.0F);
    }
  }
  const auto at = [n](int x, int z) {
    return static_cast<std::uint32_t>((z * (n + 1)) + x);
  };
  for (int z = 0; z < n; ++z) {
    for (int x = 0; x < n; ++x) {
      mesh.indices.insert(mesh.indices.end(),
                          {at(x, z), at(x, z + 1), at(x + 1, z), at(x + 1, z),
                           at(x, z + 1), at(x + 1, z + 1)});
    }
  }
  return mesh;
}

bool build(const Mesh &mesh, rd::ClusterDag *out) {
  return rd::build_cluster_dag(mesh.positions.data(), mesh.positions.size(),
                               mesh.indices.data(), mesh.indices.size(),
                               out) == rd::ClusterDagError::None;
}

using Edge = std::pair<std::uint32_t, std::uint32_t>;

/// How many selected triangles border each edge.
std::map<Edge, int> edge_counts(const rd::ClusterDag &dag,
                                const std::vector<std::uint32_t> &clusters) {
  std::map<Edge, int> counts;
  for (const std::uint32_t c : clusters) {
    const rd::ClusterDagCluster &cluster = dag.clusters[c];
    for (std::uint32_t t = 0U; t < cluster.triangleCount; ++t) {
      const std::uint32_t *tri =
          dag.indices.data() + cluster.firstIndex + (t * 3U);
      for (int k = 0; k < 3; ++k) {
        const std::uint32_t a = tri[k];
        const std::uint32_t b = tri[(k + 1) % 3];
        ++counts[Edge(std::min(a, b), std::max(a, b))];
      }
    }
  }
  return counts;
}

std::vector<std::uint32_t> finest(const rd::ClusterDag &dag) {
  std::vector<std::uint32_t> out;
  for (std::uint32_t i = 0U; i < dag.clusters.size(); ++i) {
    if (dag.clusters[i].level == 0U) {
      out.push_back(i);
    }
  }
  return out;
}

std::vector<std::uint32_t> roots(const rd::ClusterDag &dag) {
  std::vector<std::uint32_t> out;
  for (std::uint32_t i = 0U; i < dag.clusters.size(); ++i) {
    if (dag.clusters[i].group == rd::kNoClusterGroup) {
      out.push_back(i);
    }
  }
  return out;
}

/// Edges of the mesh's own triangles that only one of them borders.
std::vector<Edge> outline(const Mesh &mesh) {
  std::map<Edge, int> counts;
  for (std::size_t i = 0U; i < mesh.indices.size(); i += 3U) {
    for (std::size_t k = 0U; k < 3U; ++k) {
      const std::uint32_t a = mesh.indices[i + k];
      const std::uint32_t b = mesh.indices[i + ((k + 1U) % 3U)];
      ++counts[Edge(std::min(a, b), std::max(a, b))];
    }
  }
  std::vector<Edge> out;
  for (const auto &[edge, count] : counts) {
    if (count == 1) {
      out.push_back(edge);
    }
  }
  return out;
}

void check_structure(const char *name, const Mesh &mesh,
                     const rd::ClusterDag &dag) {
  std::uint32_t finestTriangles = 0U;
  std::uint32_t rootTriangles = 0U;
  bool sized = true;
  for (const rd::ClusterDagCluster &c : dag.clusters) {
    sized = sized && (c.triangleCount > 0U) &&
            (c.triangleCount <= rd::kMaxClusterTriangles);
    finestTriangles += (c.level == 0U) ? c.triangleCount : 0U;
    rootTriangles +=
        (c.group == rd::kNoClusterGroup) ? c.triangleCount : 0U;
  }
  std::printf("cluster_dag_test: %s: %u clusters over %u levels, %u to %u "
              "triangles\n",
              name, static_cast<unsigned>(dag.clusters.size()),
              static_cast<unsigned>(dag.levelCount), finestTriangles,
              rootTriangles);
  g_tests.check(sized, "every cluster holds 1 to 128 triangles");
  g_tests.check(finestTriangles * 3U == mesh.indices.size(),
                "the finest level holds every input triangle");
  g_tests.check(dag.levelCount > 2U, "the graph has several levels");
  g_tests.check(rootTriangles <= 4U * rd::kMaxClusterTriangles,
                "the roots are a few clusters");
}

std::uint32_t selected_triangles(const rd::ClusterDag &dag,
                                 const std::vector<std::uint32_t> &clusters) {
  std::uint32_t sum = 0U;
  for (const std::uint32_t c : clusters) {
    sum += dag.clusters[c].triangleCount;
  }
  return sum;
}

/// From each eye, a coarser threshold never selects more triangles.
void check_coarsening(const rd::ClusterDag &dag, const Vec3 &centre,
                      float scale) {
  bool coarser = true;
  for (float distance : {1.5F, 4.0F, 20.0F}) {
    const Vec3 eye = engine::math::add(
        centre, Vec3(distance * 0.6F, distance * 0.5F, distance * 0.62F));
    std::uint32_t last = std::numeric_limits<std::uint32_t>::max();
    for (float threshold : {0.0F, 0.25F, 1.0F, 4.0F, 16.0F, 64.0F}) {
      std::vector<std::uint32_t> selected;
      rd::select_clusters(dag, eye, 1000.0F * scale, threshold, &selected);
      const std::uint32_t count = selected_triangles(dag, selected);
      coarser = coarser && (count <= last);
      last = count;
    }
  }
  g_tests.check(coarser, "a coarser threshold never selects more triangles");
}

bool sphere_holds(const rd::ClusterLod &outer,
                  const rd::ClusterLod &inner) noexcept {
  const float d = engine::math::distance(outer.center, inner.center);
  return d + inner.radius <= outer.radius * 1.0001F + 1.0e-5F;
}

void check_nesting(const rd::ClusterDag &dag) {
  bool nested = true;
  bool shared = true;
  std::map<std::uint32_t, rd::ClusterLod> parentOfGroup;
  for (const rd::ClusterDagCluster &c : dag.clusters) {
    if (c.group == rd::kNoClusterGroup) {
      nested = nested && std::isinf(c.parent.error);
      continue;
    }
    nested = nested && (c.parent.error >= c.self.error) &&
             sphere_holds(c.parent, c.self);
    const auto [it, inserted] = parentOfGroup.emplace(c.group, c.parent);
    shared = shared &&
             (inserted || ((it->second.error == c.parent.error) &&
                           (it->second.radius == c.parent.radius) &&
                           (it->second.center.x == c.parent.center.x)));
  }
  g_tests.check(nested, "parent errors grow and parent spheres hold their "
                        "children's");
  g_tests.check(shared, "every cluster of a group shares one parent");
}

/// Selections from eyes along a line out from the mesh, at several
/// thresholds, each checked by `cut_ok`.
template <typename CutOk>
bool every_view(const rd::ClusterDag &dag, const Vec3 &centre, float scale,
                CutOk cutOk) {
  bool ok = true;
  for (float distance : {1.5F, 2.5F, 4.0F, 8.0F, 20.0F, 60.0F}) {
    for (float threshold : {0.25F, 1.0F, 4.0F, 16.0F}) {
      const Vec3 eye = engine::math::add(
          centre, Vec3(distance * 0.6F, distance * 0.5F, distance * 0.62F));
      std::vector<std::uint32_t> selected;
      rd::select_clusters(dag, eye, 1000.0F * scale, threshold, &selected);
      ok = ok && !selected.empty() && cutOk(selected);
    }
  }
  return ok;
}

void check_sphere_cuts(const rd::ClusterDag &dag) {
  const auto closed = [&dag](const std::vector<std::uint32_t> &selected) {
    for (const auto &[edge, count] : edge_counts(dag, selected)) {
      if (count != 2) {
        return false;
      }
    }
    return true;
  };
  g_tests.check(every_view(dag, Vec3(0, 0, 0), 1.0F, closed),
                "every view of the sphere selects a closed surface");
  std::vector<std::uint32_t> full;
  rd::select_clusters(dag, Vec3(0, 0, 5), 1000.0F, 0.0F, &full);
  g_tests.check(full == finest(dag),
                "a zero threshold selects the full mesh");
  std::vector<std::uint32_t> coarse;
  rd::select_clusters(dag, Vec3(0, 0, 5), 1000.0F,
                      std::numeric_limits<float>::max(), &coarse);
  g_tests.check(coarse == roots(dag),
                "an unbounded threshold selects the roots");
}

void check_grid_cuts(const Mesh &mesh, const rd::ClusterDag &dag) {
  const std::vector<Edge> border = outline(mesh);
  const auto cut = [&dag, &border](const std::vector<std::uint32_t> &selected) {
    std::vector<Edge> open;
    for (const auto &[edge, count] : edge_counts(dag, selected)) {
      if ((count != 1) && (count != 2)) {
        return false;
      }
      if (count == 1) {
        open.push_back(edge);
      }
    }
    return open == border;
  };
  g_tests.check(every_view(dag, Vec3(5, 0, 5), 5.0F, cut),
                "every view of the grid keeps its outline and closes inside");
}

std::uint64_t cooked_hash(const rd::ClusterDag &dag) {
  std::vector<std::uint8_t> bytes;
  rd::write_cluster_dag(dag, &bytes);
  std::uint64_t hash = engine::core::kFnv1a64Offset;
  for (const std::uint8_t byte : bytes) {
    hash = engine::core::fnv1a_64_append(hash, byte);
  }
  return hash;
}

/// The icosphere's cooked bytes, hashed. Its vertices come from square
/// roots and divisions alone, which IEEE 754 rounds the same everywhere,
/// so every CI lane must reproduce this; a change to the builder that
/// moves it is a format change and re-pins it.
constexpr std::uint64_t kIcosphereCookedHash = 0xe02740255754e2c4ULL;

void check_cooked_form(const Mesh &mesh, const rd::ClusterDag &dag) {
  rd::ClusterDag again;
  g_tests.check(build(mesh, &again) && (cooked_hash(again) == cooked_hash(dag)),
                "the same mesh builds the same bytes");
  std::vector<std::uint8_t> bytes;
  rd::write_cluster_dag(dag, &bytes);
  rd::ClusterDag read;
  std::vector<std::uint8_t> reread;
  g_tests.check(rd::read_cluster_dag(bytes.data(), bytes.size(), &read) &&
                    ((rd::write_cluster_dag(read, &reread)), reread == bytes),
                "the cooked form round-trips");
  std::vector<std::uint8_t> bad = bytes;
  bad[0] = 'X';
  rd::ClusterDag untouched;
  g_tests.check(!rd::read_cluster_dag(bad.data(), bad.size(), &untouched) &&
                    untouched.clusters.empty(),
                "a wrong magic is refused");
  bad = bytes;
  bad[4] = 9U;
  g_tests.check(!rd::read_cluster_dag(bad.data(), bad.size(), &untouched),
                "another version is refused");
  g_tests.check(!rd::read_cluster_dag(bytes.data(), bytes.size() - 1U,
                                      &untouched),
                "a truncated form is refused");
  bad = bytes;
  const std::size_t firstIndex = 24U + (dag.positions.size() * 12U);
  bad[firstIndex + 3U] = 0x7FU;
  g_tests.check(!rd::read_cluster_dag(bad.data(), bad.size(), &untouched),
                "an index past the positions is refused");
  const std::size_t firstCluster =
      firstIndex + (dag.indices.size() * 4U);
  bad = bytes;
  bad[firstCluster + 4U] = 129U;
  g_tests.check(!rd::read_cluster_dag(bad.data(), bad.size(), &untouched),
                "a cluster past 128 triangles is refused");
  bad = bytes;
  bad[firstCluster + 8U] = static_cast<std::uint8_t>(dag.levelCount);
  g_tests.check(!rd::read_cluster_dag(bad.data(), bad.size(), &untouched),
                "a level past the graph's is refused");
  g_tests.check(untouched.clusters.empty() && untouched.indices.empty(),
                "a refused read leaves the destination unchanged");
}

void check_refusals() {
  rd::ClusterDag dag;
  const Vec3 points[3] = {{0, 0, 0}, {1, 0, 0}, {0, 1, 0}};
  const std::uint32_t degenerate[3] = {0U, 0U, 1U};
  const std::uint32_t outside[3] = {0U, 1U, 3U};
  const std::uint32_t two[2] = {0U, 1U};
  g_tests.check(rd::build_cluster_dag(points, 3U, two, 2U, &dag) ==
                    rd::ClusterDagError::EmptyMesh,
                "an index count that is not whole triangles is refused");
  g_tests.check(rd::build_cluster_dag(points, 3U, degenerate, 3U, &dag) ==
                    rd::ClusterDagError::EmptyMesh,
                "a mesh of degenerate triangles is empty");
  g_tests.check(rd::build_cluster_dag(points, 3U, outside, 3U, &dag) ==
                    rd::ClusterDagError::InvalidMesh,
                "an index past the vertices is refused");
  const Vec3 bad[3] = {{0, 0, 0}, {std::numeric_limits<float>::quiet_NaN(), 0, 0},
                       {0, 1, 0}};
  const std::uint32_t one[3] = {0U, 1U, 2U};
  g_tests.check(rd::build_cluster_dag(bad, 3U, one, 3U, &dag) ==
                    rd::ClusterDagError::InvalidMesh,
                "a position that is not finite is refused");
  g_tests.check((rd::build_cluster_dag(points, 3U, one, 3U, &dag) ==
                 rd::ClusterDagError::None) &&
                    (dag.levelCount == 1U) && (dag.clusters.size() == 1U),
                "one triangle is one root cluster");
}

} // namespace

int main() {
  const Mesh sphere = icosphere(5);
  rd::ClusterDag sphereDag;
  g_tests.check(build(sphere, &sphereDag), "the icosphere builds");
  check_structure("icosphere", sphere, sphereDag);
  check_nesting(sphereDag);
  check_coarsening(sphereDag, Vec3(0, 0, 0), 1.0F);
  check_sphere_cuts(sphereDag);
  check_cooked_form(sphere, sphereDag);
  std::printf("cluster_dag_test: icosphere cooked hash %016llx\n",
              static_cast<unsigned long long>(cooked_hash(sphereDag)));
  g_tests.check(cooked_hash(sphereDag) == kIcosphereCookedHash,
                "the icosphere cooks to the same bytes on every platform");

  const Mesh grid = rippled_grid(100);
  rd::ClusterDag gridDag;
  g_tests.check(build(grid, &gridDag), "the grid builds");
  check_structure("grid", grid, gridDag);
  check_nesting(gridDag);
  check_coarsening(gridDag, Vec3(5, 0, 5), 5.0F);
  check_grid_cuts(grid, gridDag);
  check_refusals();
  return g_tests.finish("cluster_dag");
}
