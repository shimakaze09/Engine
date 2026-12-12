// Implements the cluster DAG's cooked byte form declared in
// engine/renderer/cluster_dag.h: a "CDAG" header, its version and counts,
// then the positions, indices and clusters, every value little-endian.

#include "engine/renderer/cluster_dag.h"

#include <cstring>
#include <initializer_list>
#include <utility>
#include <vector>

namespace engine::renderer {

namespace {

/// Bytes the header takes: magic, version, then four counts.
constexpr std::size_t kHeaderBytes = 24U;
/// Bytes one cluster takes: four integers, two levels of detail of five
/// floats, and a four-float bounding sphere.
constexpr std::size_t kClusterBytes = (4U + 5U + 5U + 4U) * 4U;

void put_u32(std::vector<std::uint8_t> &out, std::uint32_t value) {
  for (int shift = 0; shift < 32; shift += 8) {
    out.push_back(static_cast<std::uint8_t>(value >> shift));
  }
}

void put_f32(std::vector<std::uint8_t> &out, float value) {
  std::uint32_t bits = 0U;
  std::memcpy(&bits, &value, sizeof(bits));
  put_u32(out, bits);
}

void put_lod(std::vector<std::uint8_t> &out, const ClusterLod &lod) {
  put_f32(out, lod.center.x);
  put_f32(out, lod.center.y);
  put_f32(out, lod.center.z);
  put_f32(out, lod.radius);
  put_f32(out, lod.error);
}

/// A cursor over the cooked bytes; every read fails once one ran past the
/// end.
struct Reader final {
  const std::uint8_t *bytes = nullptr;
  std::size_t size = 0U;
  std::size_t at = 0U;
  bool ok = true;

  std::uint32_t u32() noexcept {
    if ((size - at) < 4U) {
      ok = false;
      return 0U;
    }
    std::uint32_t value = 0U;
    for (int shift = 0; shift < 32; shift += 8) {
      value |= static_cast<std::uint32_t>(bytes[at++]) << shift;
    }
    return value;
  }

  float f32() noexcept {
    const std::uint32_t bits = u32();
    float value = 0.0F;
    std::memcpy(&value, &bits, sizeof(value));
    return value;
  }

  math::Vec3 vec3() noexcept {
    const float x = f32();
    const float y = f32();
    const float z = f32();
    return math::Vec3(x, y, z);
  }

  ClusterLod lod() noexcept {
    ClusterLod out{};
    out.center = vec3();
    out.radius = f32();
    out.error = f32();
    return out;
  }
};

ClusterDagCluster read_cluster(Reader &r) noexcept {
  ClusterDagCluster c{};
  c.firstIndex = r.u32();
  c.triangleCount = r.u32();
  c.level = r.u32();
  c.group = r.u32();
  c.self = r.lod();
  c.parent = r.lod();
  c.boundsCenter = r.vec3();
  c.boundsRadius = r.f32();
  return c;
}

/// Whether every cluster holds 1 to kMaxClusterTriangles triangles within
/// the index array at a level within the graph's, and every index names a
/// position.
bool consistent(const ClusterDag &dag) noexcept {
  for (const ClusterDagCluster &c : dag.clusters) {
    const std::uint64_t end = static_cast<std::uint64_t>(c.firstIndex) +
                              (static_cast<std::uint64_t>(c.triangleCount) * 3U);
    if ((c.triangleCount == 0U) || (c.triangleCount > kMaxClusterTriangles) ||
        (c.level >= dag.levelCount) || (end > dag.indices.size())) {
      return false;
    }
  }
  for (const std::uint32_t index : dag.indices) {
    if (index >= dag.positions.size()) {
      return false;
    }
  }
  return true;
}

} // namespace

void write_cluster_dag(const ClusterDag &dag, std::vector<std::uint8_t> *out) {
  if (out == nullptr) {
    return;
  }
  out->clear();
  out->insert(out->end(), {'C', 'D', 'A', 'G'});
  put_u32(*out, kClusterDagVersion);
  put_u32(*out, dag.levelCount);
  put_u32(*out, static_cast<std::uint32_t>(dag.positions.size()));
  put_u32(*out, static_cast<std::uint32_t>(dag.indices.size()));
  put_u32(*out, static_cast<std::uint32_t>(dag.clusters.size()));
  for (const math::Vec3 &p : dag.positions) {
    put_f32(*out, p.x);
    put_f32(*out, p.y);
    put_f32(*out, p.z);
  }
  for (const std::uint32_t index : dag.indices) {
    put_u32(*out, index);
  }
  for (const ClusterDagCluster &c : dag.clusters) {
    put_u32(*out, c.firstIndex);
    put_u32(*out, c.triangleCount);
    put_u32(*out, c.level);
    put_u32(*out, c.group);
    put_lod(*out, c.self);
    put_lod(*out, c.parent);
    put_f32(*out, c.boundsCenter.x);
    put_f32(*out, c.boundsCenter.y);
    put_f32(*out, c.boundsCenter.z);
    put_f32(*out, c.boundsRadius);
  }
}

bool read_cluster_dag(const std::uint8_t *bytes, std::size_t size,
                      ClusterDag *out) {
  if ((bytes == nullptr) || (out == nullptr) || (size < kHeaderBytes) ||
      (std::memcmp(bytes, "CDAG", 4U) != 0)) {
    return false;
  }
  Reader r{bytes, size, 4U, true};
  const std::uint32_t version = r.u32();
  ClusterDag dag;
  dag.levelCount = r.u32();
  const std::uint64_t positions = r.u32();
  const std::uint64_t indices = r.u32();
  const std::uint64_t clusters = r.u32();
  const std::uint64_t expected = kHeaderBytes + (positions * 12U) +
                                 (indices * 4U) + (clusters * kClusterBytes);
  if ((version != kClusterDagVersion) || (expected != size)) {
    return false;
  }
  dag.positions.reserve(positions);
  for (std::uint64_t i = 0U; i < positions; ++i) {
    dag.positions.push_back(r.vec3());
  }
  dag.indices.reserve(indices);
  for (std::uint64_t i = 0U; i < indices; ++i) {
    dag.indices.push_back(r.u32());
  }
  dag.clusters.reserve(clusters);
  for (std::uint64_t i = 0U; i < clusters; ++i) {
    dag.clusters.push_back(read_cluster(r));
  }
  if (!r.ok || !consistent(dag)) {
    return false;
  }
  *out = std::move(dag);
  return true;
}

} // namespace engine::renderer
