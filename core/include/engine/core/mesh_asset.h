// Declares the cooked mesh file format: its header, the vertex streams a
// mesh carries and where each sits in an interleaved vertex, and the
// sections a v4 mesh divides its indices into. The packer writes it and
// the renderer, the collider builder and the thumbnailer read it, so the
// layout has this one owner.

#pragma once

#include <cstdint>
#include <initializer_list>

namespace engine::core {

inline constexpr std::uint32_t kMeshAssetMagic = 0x4D455348U;
inline constexpr std::uint32_t kMeshAssetVersion = 1U;
inline constexpr std::uint32_t kMeshAssetVersion2 = 2U;
inline constexpr std::uint32_t kMeshAssetVersion3 = 3U;
inline constexpr std::uint32_t kMeshAssetVersion4 = 4U;

// v1: 6 floats per vertex (position3 + normal3)
// v2: 8 floats per vertex (position3 + normal3 + uv2)
// v3: 16 floats per vertex (position3 + normal3 + uv2 + joints4 + weights4);
//     skinned meshes always carry the uv slot (zeroed when the source has
//     none) and store joint indices as exact small floats.
// v4: the header, a MeshAssetStreams block naming the streams and the
//     section count, that many MeshAssetSection records, then the
//     vertices interleaved as mesh_vertex_layout gives and the indices.
//     The packer writes v4 only for a mesh v1 to v3 cannot hold: one with
//     a second UV set, vertex colours or more than one section.
struct MeshAssetHeader final {
  std::uint32_t magic = kMeshAssetMagic;
  std::uint32_t version = kMeshAssetVersion;
  std::uint32_t vertexCount = 0U;
  std::uint32_t indexCount = 0U;
};

/// The vertex streams a mesh carries besides position and normal, which
/// every vertex has, as bits of MeshAssetStreams::streams.
inline constexpr std::uint32_t kMeshStreamTexCoord0 = 1U << 0U;
inline constexpr std::uint32_t kMeshStreamTexCoord1 = 1U << 1U;
inline constexpr std::uint32_t kMeshStreamColor = 1U << 2U;
inline constexpr std::uint32_t kMeshStreamSkin = 1U << 3U;
inline constexpr std::uint32_t kMeshStreamMask = (1U << 4U) - 1U;

/// The most sections one mesh holds, and so the most material slots its
/// sections may name.
inline constexpr std::uint32_t kMaxMeshSections = 16U;

/// What follows a v4 header: the streams every vertex carries, and how
/// many sections follow.
struct MeshAssetStreams final {
  std::uint32_t streams = 0U;
  std::uint32_t sectionCount = 0U;
};

/// A run of a mesh's indices drawn with one material: `indexCount`
/// indices from `firstIndex`, with material slot `materialSlot`. A v4
/// mesh's sections tile its indices in order.
struct MeshAssetSection final {
  std::uint32_t firstIndex = 0U;
  std::uint32_t indexCount = 0U;
  std::uint32_t materialSlot = 0U;
};

/// The offset, in MeshVertexLayout, of a stream the mesh lacks.
inline constexpr std::uint32_t kMeshStreamAbsent = 0xFFFFFFFFU;

/// Where each stream sits in an interleaved vertex, in floats, and the
/// floats one vertex takes. Position is at 0 and the normal at 3 in every
/// layout; the others follow in the order texcoord 0, texcoord 1, colour,
/// joints, weights, so v1 to v3 are the layouts of their streams.
struct MeshVertexLayout final {
  std::uint32_t strideFloats = 6U;
  std::uint32_t texCoord0 = kMeshStreamAbsent;
  std::uint32_t texCoord1 = kMeshStreamAbsent;
  std::uint32_t color = kMeshStreamAbsent;
  std::uint32_t joints = kMeshStreamAbsent;
  std::uint32_t weights = kMeshStreamAbsent;
};

/// The interleaved layout of a vertex carrying `streams`.
constexpr MeshVertexLayout mesh_vertex_layout(std::uint32_t streams) noexcept {
  MeshVertexLayout layout{};
  const auto take = [&layout](std::uint32_t floats) noexcept {
    const std::uint32_t offset = layout.strideFloats;
    layout.strideFloats += floats;
    return offset;
  };
  if ((streams & kMeshStreamTexCoord0) != 0U) {
    layout.texCoord0 = take(2U);
  }
  if ((streams & kMeshStreamTexCoord1) != 0U) {
    layout.texCoord1 = take(2U);
  }
  if ((streams & kMeshStreamColor) != 0U) {
    layout.color = take(4U);
  }
  if ((streams & kMeshStreamSkin) != 0U) {
    layout.joints = take(4U);
    layout.weights = take(4U);
  }
  return layout;
}

/// Whether a mesh may carry `streams`: only known bits, and a skinned
/// vertex carries texcoord 0, zeroed when the source had none, so every
/// skinned layout is v3's with any other stream between.
constexpr bool mesh_streams_valid(std::uint32_t streams) noexcept {
  return ((streams & ~kMeshStreamMask) == 0U) &&
         (((streams & kMeshStreamSkin) == 0U) ||
          ((streams & kMeshStreamTexCoord0) != 0U));
}

/// The streams of a v1, v2 or v3 file; kMeshStreamAbsent for any other
/// version, which names no fixed layout.
constexpr std::uint32_t mesh_legacy_streams(std::uint32_t version) noexcept {
  switch (version) {
  case kMeshAssetVersion:
    return 0U;
  case kMeshAssetVersion2:
    return kMeshStreamTexCoord0;
  case kMeshAssetVersion3:
    return kMeshStreamTexCoord0 | kMeshStreamSkin;
  default:
    return kMeshStreamAbsent;
  }
}

/// The version that holds a mesh with `streams` and `sectionCount`
/// sections: v1 to v3 when one of them has exactly those streams and the
/// mesh is one section, else v4.
constexpr std::uint32_t mesh_file_version(std::uint32_t streams,
                                          std::uint32_t sectionCount) noexcept {
  if (sectionCount <= 1U) {
    for (const std::uint32_t version :
         {kMeshAssetVersion, kMeshAssetVersion2, kMeshAssetVersion3}) {
      if (mesh_legacy_streams(version) == streams) {
        return version;
      }
    }
  }
  return kMeshAssetVersion4;
}

/// Whether `sections` tile `indexCount` indices: in order, each starting
/// where the one before ended, the first at 0 and the last ending at
/// `indexCount`, none empty, each naming a slot below kMaxMeshSections. A
/// mesh without indices has one section, of none.
constexpr bool mesh_sections_tile(const MeshAssetSection *sections,
                                  std::uint32_t sectionCount,
                                  std::uint32_t indexCount) noexcept {
  if ((sections == nullptr) || (sectionCount == 0U) ||
      (sectionCount > kMaxMeshSections) ||
      ((indexCount == 0U) && (sectionCount != 1U))) {
    return false;
  }
  std::uint64_t next = 0U;
  for (std::uint32_t i = 0U; i < sectionCount; ++i) {
    const MeshAssetSection &section = sections[i];
    if ((section.firstIndex != next) ||
        (section.materialSlot >= kMaxMeshSections) ||
        ((section.indexCount == 0U) && (indexCount != 0U))) {
      return false;
    }
    next += section.indexCount;
  }
  return next == indexCount;
}

} // namespace engine::core
