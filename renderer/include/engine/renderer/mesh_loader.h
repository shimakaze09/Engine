// Declares mesh loader types and APIs for the Engine renderer system.

#pragma once

#include <array>
#include <cstddef>
#include <cstdint>

#include "engine/core/mesh_asset.h"
#include "engine/core/nothrow_buffer.h"
#include "engine/math/vec3.h"
#include "engine/renderer/command_buffer_builder.h"
#include "engine/renderer/render_device.h"

namespace engine::renderer {

/// The sections of a mesh: runs of its indices, each drawn with the
/// material of its slot (core::MeshAssetSection), in index order.
using MeshSections = std::array<core::MeshAssetSection, core::kMaxMeshSections>;

/// Uploaded mesh: device geometry plus its owned vertex/index buffers, and
/// its sections, at least one, tiling its indices. Beside position and
/// normal every vertex carries texcoord 0, (0, 0) where the source has none,
/// and the streams the flags name.
struct GpuMesh final {
  DeviceGeometryHandle geometry{};
  DeviceBufferHandle vertexBuffer{};
  DeviceBufferHandle indexBuffer{};
  std::uint32_t vertexCount = 0U;
  std::uint32_t indexCount = 0U;
  bool hasUV1 = false;
  bool hasColor = false;
  bool hasSkin = false;
  MeshSections sections{};
  std::uint32_t sectionCount = 0U;
  /// Object-space box around the vertex positions, computed at upload.
  /// Render prep culls a draw with it transformed by the draw's matrix. A
  /// skinned mesh's box is its bind pose widened by kSkinnedBoundsMargin,
  /// since the pose moves vertices outside it.
  math::Vec3 boundsCenter = math::Vec3(0.0F, 0.0F, 0.0F);
  math::Vec3 boundsHalfExtents = math::Vec3(0.0F, 0.0F, 0.0F);
};

/// Fraction of its bind-pose extent a skinned mesh's bounds are widened
/// by on every side: a pose reaches past the bind pose (an arm raised
/// above the head, a crouch), and the culling box must still hold it.
inline constexpr float kSkinnedBoundsMargin = 0.5F;

/// Fixed table mapping MeshHandle to uploaded GpuMesh slots. Each slot
/// carries a generation counter (bumped on release) so a MeshHandle that
/// outlives its slot's reuse fails lookup instead of aliasing whatever mesh
/// was loaded into the recycled slot afterward.
struct GpuMeshRegistry final {
  static constexpr std::size_t kMaxSlots = 4096U;
  std::array<GpuMesh, kMaxSlots> meshes = std::array<GpuMesh, kMaxSlots>();
  std::array<bool, kMaxSlots> occupied{};
  std::array<std::uint32_t, kMaxSlots> generations{};
};

/// Mesh-domain alias for core::NothrowBuffer, the allocate/assign contract
/// runtime's animation payload loader shares.
template <typename T>
using MeshBuffer = core::NothrowBuffer<T>;

/// CPU-side mesh payload decoded from a cooked mesh asset file. The
/// buffers are the single source of allocation truth: float and index
/// counts derive from their sizes, so metadata can never claim more data
/// than is owned, and the move-only buffers make an accidental hot-path
/// copy a compile error (review follow-up to — the former
/// raw-array fields carried independently editable counts with no
/// capacity).
/// The streams are the flags' (mesh_data_streams), laid out as
/// core::mesh_vertex_layout gives. No sections is one section of every
/// index, material slot 0.
struct CpuMeshData final {
  MeshBuffer<float> vertices{};
  MeshBuffer<std::uint32_t> indices{};
  std::uint32_t vertexCount = 0U;
  std::size_t strideFloats = 6U;
  bool hasUVs = false;
  bool hasUV1 = false;
  bool hasColor = false;
  bool hasSkin = false;
  MeshSections sections{};
  std::uint32_t sectionCount = 0U;
};

/// The core::kMeshStream* bits `meshData`'s flags name.
std::uint32_t mesh_data_streams(const CpuMeshData &meshData) noexcept;

/// Section `section` of `mesh`: its run of indices and material slot; the
/// whole mesh, slot 0, when `section` is past its last. A mesh without
/// indices has one section, of none.
inline core::MeshAssetSection mesh_section(const GpuMesh &mesh,
                                           std::uint32_t section) noexcept {
  if (section < mesh.sectionCount) {
    return mesh.sections[section];
  }
  return core::MeshAssetSection{0U, mesh.indexCount, 0U};
}

/// The bytes `mesh`'s vertices and its 32-bit indices take on the device:
/// the cache budget's account of a mesh whose file size it was not given.
std::uint64_t gpu_mesh_payload_bytes(const GpuMesh &mesh) noexcept;

/// Claims a free slot and returns a generation-encoded handle, or
/// kInvalidMeshHandle when the registry is full.
MeshHandle register_gpu_mesh(GpuMeshRegistry *registry,
                             const GpuMesh &mesh) noexcept;
/// Registry entry for a handle; nullptr when stale (slot reused under a
/// newer generation) or absent.
const GpuMesh *lookup_gpu_mesh(const GpuMeshRegistry *registry,
                               renderer::MeshHandle handle) noexcept;
/// Releases the slot backing handle (no-op on a stale or absent handle) and
/// bumps its generation so any surviving copy of handle fails lookup.
void unload_gpu_mesh(GpuMeshRegistry *registry, MeshHandle handle) noexcept;

/// Loads the requested resource for mesh from file.
bool load_mesh_from_file(const char *path, GpuMesh *outMesh) noexcept;
/// Decodes a cooked mesh file without touching GPU state.
bool load_mesh_data_from_file(const char *path, CpuMeshData *outData,
                              std::uint64_t *outSizeBytes = nullptr) noexcept;
/// Validates a CpuMeshData payload against its declared layout: the
/// streams are valid (a skin carries texcoord 0) and the stride is their
/// layout's exactly, vertices.size() equals vertexCount times stride under
/// checked multiplication, indices (an empty buffer selects the
/// non-indexed drawArrays path) address live vertices, any sections tile
/// the indices (core::mesh_sections_tile), and skinned joint indices are
/// finite and inside the bone palette with finite weights.
bool mesh_data_valid(const CpuMeshData &meshData) noexcept;
/// Uploads decoded CPU mesh data to the current render context.
bool upload_mesh_data_to_gpu(const CpuMeshData &meshData,
                             GpuMesh *outMesh) noexcept;
/// Destroys the mesh's device geometry/buffers and clears the struct.
void unload_mesh(GpuMesh *mesh) noexcept;

// Direct GPU upload from in-memory vertex/index data (no file I/O).
// Precondition: caller must own the render context before calling this
// function.
// vertices: array of floats, 6 per vertex (pos xyz, norm xyz) when !hasUVs,
//           8 per vertex (pos xyz, norm xyz, uv xy) when hasUVs, and the uv
//           is (0, 0) everywhere when !hasUVs.
// indices: may be nullptr when indexCount == 0 (drawArrays path).
bool build_gpu_mesh_from_data(const float *vertices, std::uint32_t vertexCount,
                              const std::uint32_t *indices,
                              std::uint32_t indexCount, bool hasUVs,
                              GpuMesh *outMesh) noexcept;

} // namespace engine::renderer
