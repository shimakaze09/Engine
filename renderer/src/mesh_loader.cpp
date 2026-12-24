// Implements mesh loader behavior for the Engine renderer system.

#include "engine/renderer/mesh_loader.h"

#include "engine/renderer/command_buffer_builder.h"
#include "engine/renderer/renderer_lifetime.h"

#include <algorithm>
#include <cmath>
#include <cstddef>
#include <cstdint>
#include <cstdio>
#include <limits>
#include <memory>
#include <new>

#include "engine/core/logging.h"
#include "engine/core/mesh_asset.h"
#include "engine/renderer/render_device.h"

#include "engine/content/asset_staleness.h"
#include "mesh_handle_codec.h"

namespace engine::renderer {

namespace {

constexpr std::uint32_t kMaxMeshVertexCount = 1000000U;
constexpr std::uint32_t kMaxMeshIndexCount = 3000000U;

/// Reads exact data.
bool read_exact(FILE *file, void *data, std::size_t sizeBytes) noexcept {
  if ((file == nullptr) || (data == nullptr) || (sizeBytes == 0U)) {
    return false;
  }

  return std::fread(data, 1U, sizeBytes, file) == sizeBytes;
}

bool checked_mul(std::size_t lhs, std::size_t rhs,
                 std::size_t *outResult) noexcept {
  if (outResult == nullptr) {
    return false;
  }

  if ((lhs != 0U) && (rhs > (std::numeric_limits<std::size_t>::max() / lhs))) {
    return false;
  }

  *outResult = lhs * rhs;
  return true;
}

bool checked_add(std::size_t lhs, std::size_t rhs,
                 std::size_t *outResult) noexcept {
  if (outResult == nullptr) {
    return false;
  }

  if (lhs > (std::numeric_limits<std::size_t>::max() - rhs)) {
    return false;
  }

  *outResult = lhs + rhs;
  return true;
}

/// Returns whether every mesh index addresses an existing vertex.
bool mesh_indices_in_range(const std::uint32_t *indices,
                           std::uint32_t indexCount,
                           std::uint32_t vertexCount) noexcept {
  if (indexCount == 0U) {
    return true;
  }
  if ((indices == nullptr) || (vertexCount == 0U)) {
    return false;
  }

  for (std::uint32_t index = 0U; index < indexCount; ++index) {
    if (indices[index] >= vertexCount) {
      return false;
    }
  }
  return true;
}

void delete_mesh_resources(const RenderDevice *dev, GpuMesh *mesh) noexcept {
  if ((mesh == nullptr) || (dev == nullptr)) {
    return;
  }

  if ((mesh->geometry != kInvalidDeviceGeometry) &&
      (dev->destroy_geometry != nullptr)) {
    dev->destroy_geometry(mesh->geometry);
  }
  if ((mesh->indexBuffer != kInvalidDeviceBuffer) &&
      (dev->destroy_buffer != nullptr)) {
    dev->destroy_buffer(mesh->indexBuffer);
  }
  if ((mesh->vertexBuffer != kInvalidDeviceBuffer) &&
      (dev->destroy_buffer != nullptr)) {
    dev->destroy_buffer(mesh->vertexBuffer);
  }
  *mesh = GpuMesh{};
}

bool mesh_upload_device_ready(const RenderDevice *dev) noexcept {
  return (dev != nullptr) && (dev->create_buffer != nullptr) &&
         (dev->destroy_buffer != nullptr) &&
         (dev->create_geometry != nullptr) &&
         (dev->destroy_geometry != nullptr);
}

/// Appends one attribute of `components` floats at float `offset` to
/// `layout`, when the stream is present.
void add_attribute(VertexLayout &layout, VertexSemantic semantic,
                   std::int32_t components, std::uint32_t offset) noexcept {
  if (offset == core::kMeshStreamAbsent) {
    return;
  }
  layout.attributes[layout.attributeCount] = {
      semantic, components, static_cast<std::int32_t>(sizeof(float) * offset)};
  ++layout.attributeCount;
}

/// The device layout of a vertex carrying `streams`, as
/// core::mesh_vertex_layout interleaves them.
VertexLayout mesh_vertex_layout(std::uint32_t streams) noexcept {
  const core::MeshVertexLayout floats = core::mesh_vertex_layout(streams);
  VertexLayout layout{};
  layout.strideBytes =
      static_cast<std::int32_t>(floats.strideFloats * sizeof(float));
  add_attribute(layout, VertexSemantic::Position, 3, 0U);
  add_attribute(layout, VertexSemantic::Normal, 3, 3U);
  add_attribute(layout, VertexSemantic::TexCoord0, 2, floats.texCoord0);
  add_attribute(layout, VertexSemantic::TexCoord1, 2, floats.texCoord1);
  add_attribute(layout, VertexSemantic::Color, 4, floats.color);
  add_attribute(layout, VertexSemantic::Joints, 4, floats.joints);
  add_attribute(layout, VertexSemantic::Weights, 4, floats.weights);
  return layout;
}

bool fail_mesh_upload(const RenderDevice *dev, GpuMesh *mesh,
                      GpuMesh *outMesh) noexcept {
  delete_mesh_resources(dev, mesh);
  if (outMesh != nullptr) {
    *outMesh = GpuMesh{};
  }
  core::log_message(core::LogLevel::Error, "renderer",
                    "failed to create mesh GPU resources");
  return false;
}

/// The interleaved vertices and the indices one upload makes buffers of.
struct MeshStreams final {
  const float *vertices = nullptr;
  std::size_t vertexFloatCount = 0U;
  const std::uint32_t *indices = nullptr;
  std::size_t indexCount = 0U;
  std::uint32_t streams = 0U;
};

/// Makes the device buffers and the geometry of `data`.
bool create_mesh_buffers(const RenderDevice *dev, const MeshStreams &data,
                         GpuMesh *mesh, GpuMesh *outMesh) noexcept {
  BufferDesc vertexDesc{};
  vertexDesc.usage = BufferUsage::Vertex;
  vertexDesc.access = BufferAccess::Static;
  vertexDesc.sizeBytes =
      static_cast<std::ptrdiff_t>(data.vertexFloatCount * sizeof(float));
  vertexDesc.data = data.vertices;
  mesh->vertexBuffer = dev->create_buffer(vertexDesc);
  if (mesh->vertexBuffer == kInvalidDeviceBuffer) {
    return fail_mesh_upload(dev, mesh, outMesh);
  }

  if (data.indexCount > 0U) {
    BufferDesc indexDesc{};
    indexDesc.usage = BufferUsage::Index;
    indexDesc.access = BufferAccess::Static;
    indexDesc.sizeBytes =
        static_cast<std::ptrdiff_t>(data.indexCount * sizeof(std::uint32_t));
    indexDesc.data = data.indices;
    mesh->indexBuffer = dev->create_buffer(indexDesc);
    if (mesh->indexBuffer == kInvalidDeviceBuffer) {
      return fail_mesh_upload(dev, mesh, outMesh);
    }
  }

  GeometryDesc geometryDesc{};
  geometryDesc.vertexBuffer = mesh->vertexBuffer;
  geometryDesc.layout = mesh_vertex_layout(data.streams);
  geometryDesc.indexBuffer = mesh->indexBuffer;
  mesh->geometry = dev->create_geometry(geometryDesc);
  if (mesh->geometry == kInvalidDeviceGeometry) {
    return fail_mesh_upload(dev, mesh, outMesh);
  }
  return true;
}

/// Gives every vertex of `data`, whose streams lack it, a texcoord 0 of
/// (0, 0). `storage` holds the vertices from then on. False, with `data` as it
/// was, without the memory for them.
bool add_zero_tex_coords(MeshStreams *data,
                         MeshBuffer<float> *storage) noexcept {
  const std::uint32_t streams = data->streams | core::kMeshStreamTexCoord0;
  const core::MeshVertexLayout layout = core::mesh_vertex_layout(streams);
  const std::size_t stride =
      core::mesh_vertex_layout(data->streams).strideFloats;
  const std::size_t vertexCount = data->vertexFloatCount / stride;
  if (!storage->allocate(vertexCount * layout.strideFloats)) {
    return false;
  }
  for (std::size_t vertex = 0U; vertex < vertexCount; ++vertex) {
    const float *from = data->vertices + (vertex * stride);
    float *to = storage->data() + (vertex * layout.strideFloats);
    std::copy(from, from + layout.texCoord0, to);
    std::copy(from + layout.texCoord0, from + stride,
              to + layout.texCoord0 + 2U);
  }
  data->vertices = storage->data();
  data->vertexFloatCount = storage->size();
  data->streams = streams;
  return true;
}

/// Uploads interleaved vertices (plus optional indices) as device buffers
/// and geometry; shared by the cooked-asset and in-memory entry points. Every
/// mesh goes up with a texcoord 0: the programs read it whatever the mesh
/// carries, and in place of an attribute that is not there bgfx gives them
/// the start of the vertex, its position.
bool upload_mesh_streams(const RenderDevice *dev, const MeshStreams &data,
                         GpuMesh *mesh, GpuMesh *outMesh) noexcept {
  if ((data.streams & core::kMeshStreamTexCoord0) != 0U) {
    return create_mesh_buffers(dev, data, mesh, outMesh);
  }
  MeshStreams completed = data;
  MeshBuffer<float> vertices{};
  if (!add_zero_tex_coords(&completed, &vertices)) {
    return fail_mesh_upload(dev, mesh, outMesh);
  }
  return create_mesh_buffers(dev, completed, mesh, outMesh);
}

} // namespace

namespace {

/// What a cooked mesh file's header and section table say about it, before
/// its payload is read: its streams and sections, and where each part of
/// the file lies.
struct MeshFileLayout final {
  core::MeshAssetHeader header{};
  std::uint32_t streams = 0U;
  MeshSections sections{};
  std::uint32_t sectionCount = 0U;
  std::size_t strideFloats = 0U;
  std::size_t vertexFloatCount = 0U;
  std::size_t vertexBytes = 0U;
  std::size_t indexBytes = 0U;
  std::size_t payloadOffset = 0U;
  std::size_t fileBytes = 0U;
};

struct FileCloser final {
  void operator()(FILE *file) const noexcept {
    if (file != nullptr) {
      std::fclose(file);
    }
  }
};
using MeshFile = std::unique_ptr<FILE, FileCloser>;

MeshFile open_mesh_file(const char *path) noexcept {
  FILE *file = nullptr;
#ifdef _WIN32
  if (fopen_s(&file, path, "rb") != 0) {
    file = nullptr;
  }
#else
  file = std::fopen(path, "rb");
#endif
  return MeshFile(file);
}

/// Reads a v4 file's streams block and section table into `layout`; false
/// for streams the format does not define or sections that do not tile
/// the indices.
bool read_section_table(FILE *file, MeshFileLayout *layout) noexcept {
  core::MeshAssetStreams block{};
  if (!read_exact(file, &block, sizeof(block)) ||
      !core::mesh_streams_valid(block.streams) || (block.sectionCount == 0U) ||
      (block.sectionCount > core::kMaxMeshSections)) {
    return false;
  }
  layout->streams = block.streams;
  layout->sectionCount = block.sectionCount;
  return read_exact(file, layout->sections.data(),
                    sizeof(core::MeshAssetSection) * block.sectionCount) &&
         core::mesh_sections_tile(layout->sections.data(), block.sectionCount,
                                  layout->header.indexCount);
}

/// Reads the header, and a v4 file's section table, into `layout`. A v1
/// to v3 file is one section of every index with its version's streams.
bool read_mesh_header(FILE *file, MeshFileLayout *layout) noexcept {
  core::MeshAssetHeader &header = layout->header;
  if (!read_exact(file, &header, sizeof(header)) ||
      (header.magic != core::kMeshAssetMagic) || (header.vertexCount == 0U) ||
      (header.vertexCount > kMaxMeshVertexCount) ||
      (header.indexCount > kMaxMeshIndexCount)) {
    return false;
  }
  if (header.version == core::kMeshAssetVersion4) {
    if (!read_section_table(file, layout)) {
      return false;
    }
    layout->payloadOffset =
        sizeof(header) + sizeof(core::MeshAssetStreams) +
        (sizeof(core::MeshAssetSection) * layout->sectionCount);
    return true;
  }
  layout->streams = core::mesh_legacy_streams(header.version);
  layout->sections[0] = core::MeshAssetSection{0U, header.indexCount, 0U};
  layout->sectionCount = 1U;
  layout->payloadOffset = sizeof(header);
  return layout->streams != core::kMeshStreamAbsent;
}

/// Sizes the payload `layout`'s header describes, under checked
/// arithmetic; false when a size overflows.
bool size_mesh_payload(MeshFileLayout *layout) noexcept {
  layout->strideFloats = core::mesh_vertex_layout(layout->streams).strideFloats;
  return checked_mul(layout->header.vertexCount, layout->strideFloats,
                     &layout->vertexFloatCount) &&
         checked_mul(layout->vertexFloatCount, sizeof(float),
                     &layout->vertexBytes) &&
         checked_mul(layout->header.indexCount, sizeof(std::uint32_t),
                     &layout->indexBytes) &&
         checked_add(layout->payloadOffset, layout->vertexBytes,
                     &layout->fileBytes) &&
         checked_add(layout->fileBytes, layout->indexBytes, &layout->fileBytes);
}

/// Whether the file is exactly as long as `layout` says, leaving it at the
/// start of the vertices.
bool file_length_matches(FILE *file, const MeshFileLayout &layout) noexcept {
  if (std::fseek(file, 0, SEEK_END) != 0) {
    return false;
  }
  const long fileSize = std::ftell(file);
  return (fileSize >= 0L) &&
         (static_cast<std::size_t>(fileSize) == layout.fileBytes) &&
         (std::fseek(file, static_cast<long>(layout.payloadOffset), SEEK_SET) ==
          0);
}

/// Reads the vertices and indices `layout` describes into `decoded`,
/// checking every index addresses a vertex. Heap allocation here is
/// intentional: mesh data is variable-size, and a load runs off the hot
/// path. The buffers are the allocation truth for every later bounds
/// check, and allocation failure stays a recoverable load failure.
bool read_mesh_payload(FILE *file, const MeshFileLayout &layout,
                       CpuMeshData *decoded) noexcept {
  const auto indexCount = static_cast<std::size_t>(layout.header.indexCount);
  if (!decoded->vertices.allocate(layout.vertexFloatCount) ||
      !read_exact(file, decoded->vertices.data(), layout.vertexBytes) ||
      !decoded->indices.allocate(indexCount)) {
    return false;
  }
  return (indexCount == 0U) ||
         (read_exact(file, decoded->indices.data(), layout.indexBytes) &&
          mesh_indices_in_range(decoded->indices.data(),
                                layout.header.indexCount,
                                layout.header.vertexCount));
}

/// Gives `decoded` the streams and sections `layout` names.
void apply_mesh_layout(const MeshFileLayout &layout,
                       CpuMeshData *decoded) noexcept {
  decoded->vertexCount = layout.header.vertexCount;
  decoded->strideFloats = layout.strideFloats;
  decoded->hasUVs = (layout.streams & core::kMeshStreamTexCoord0) != 0U;
  decoded->hasUV1 = (layout.streams & core::kMeshStreamTexCoord1) != 0U;
  decoded->hasColor = (layout.streams & core::kMeshStreamColor) != 0U;
  decoded->hasSkin = (layout.streams & core::kMeshStreamSkin) != 0U;
  decoded->sections = layout.sections;
  decoded->sectionCount = layout.sectionCount;
}

} // namespace

std::uint32_t mesh_data_streams(const CpuMeshData &meshData) noexcept {
  std::uint32_t streams = 0U;
  streams |= meshData.hasUVs ? core::kMeshStreamTexCoord0 : 0U;
  streams |= meshData.hasUV1 ? core::kMeshStreamTexCoord1 : 0U;
  streams |= meshData.hasColor ? core::kMeshStreamColor : 0U;
  streams |= meshData.hasSkin ? core::kMeshStreamSkin : 0U;
  return streams;
}

std::uint64_t gpu_mesh_payload_bytes(const GpuMesh &mesh) noexcept {
  std::uint32_t streams = core::kMeshStreamTexCoord0;
  streams |= mesh.hasUV1 ? core::kMeshStreamTexCoord1 : 0U;
  streams |= mesh.hasColor ? core::kMeshStreamColor : 0U;
  streams |= mesh.hasSkin ? core::kMeshStreamSkin : 0U;
  const std::uint64_t vertexFloats =
      core::mesh_vertex_layout(streams).strideFloats;
  return (static_cast<std::uint64_t>(mesh.vertexCount) * vertexFloats *
          sizeof(float)) +
         (static_cast<std::uint64_t>(mesh.indexCount) * sizeof(std::uint32_t));
}

/// Decodes a cooked mesh file without touching GPU state.
bool load_mesh_data_from_file(const char *path, CpuMeshData *outData,
                              std::uint64_t *outSizeBytes) noexcept {
  if ((path == nullptr) || (outData == nullptr)) {
    return false;
  }

  *outData = CpuMeshData{};
  if (outSizeBytes != nullptr) {
    *outSizeBytes = 0ULL;
  }

  // A torn or mixed cook generation is rejected, not loaded; the
  // staleness warning only applies to an accepted generation.
  if (!content::cooked_asset_generation_ok(path)) {
    return false;
  }
  content::warn_if_cooked_asset_stale(path);

  const MeshFile file = open_mesh_file(path);
  MeshFileLayout layout{};
  CpuMeshData decoded{};
  if (!file || !read_mesh_header(file.get(), &layout) ||
      !size_mesh_payload(&layout) || !file_length_matches(file.get(), layout) ||
      !read_mesh_payload(file.get(), layout, &decoded)) {
    return false;
  }
  apply_mesh_layout(layout, &decoded);
  if (!mesh_data_valid(decoded)) {
    char message[640] = {};
    std::snprintf(message, sizeof(message),
                  "%s: mesh asset payload failed validation", path);
    core::log_message(core::LogLevel::Error, "renderer", message);
    return false;
  }

  *outData = std::move(decoded);
  if (outSizeBytes != nullptr) {
    *outSizeBytes = static_cast<std::uint64_t>(layout.fileBytes);
  }
  return true;
}

// Precondition: caller must own the render context before calling this
// function. Context acquisition and release are the engine loop's responsibility;
// the renderer must not acquire or release the context internally.
bool load_mesh_from_file(const char *path, GpuMesh *outMesh) noexcept {
  if ((path == nullptr) || (outMesh == nullptr)) {
    return false;
  }

  *outMesh = GpuMesh{};

  CpuMeshData meshData{};
  if (!load_mesh_data_from_file(path, &meshData)) {
    char message[640] = {};
    std::snprintf(message, sizeof(message), "%s: failed to read mesh asset",
                  path);
    core::log_message(core::LogLevel::Error, "renderer", message);
    return false;
  }

  return upload_mesh_data_to_gpu(meshData, outMesh);
}

namespace {

/// Whether the vertex buffer holds exactly `meshData`'s vertices in the
/// layout its streams name.
bool mesh_vertices_fit(const CpuMeshData &meshData) noexcept {
  const std::uint32_t streams = mesh_data_streams(meshData);
  if ((meshData.vertexCount == 0U) || meshData.vertices.empty() ||
      !core::mesh_streams_valid(streams) ||
      (meshData.strideFloats !=
       core::mesh_vertex_layout(streams).strideFloats)) {
    return false;
  }
  // The vector size IS the allocation, so this equality proves every
  // per-vertex access below (and the GPU upload) stays in bounds.
  std::size_t expectedFloatCount = 0U;
  return checked_mul(static_cast<std::size_t>(meshData.vertexCount),
                     meshData.strideFloats, &expectedFloatCount) &&
         (meshData.vertices.size() == expectedFloatCount);
}

/// Whether every index addresses a vertex and any sections tile them.
bool mesh_indices_fit(const CpuMeshData &meshData) noexcept {
  if (meshData.indices.size() >
      static_cast<std::size_t>(std::numeric_limits<std::uint32_t>::max())) {
    return false;
  }
  const auto indexCount = static_cast<std::uint32_t>(meshData.indices.size());
  return mesh_indices_in_range(meshData.indices.data(), indexCount,
                               meshData.vertexCount) &&
         ((meshData.sectionCount == 0U) ||
          core::mesh_sections_tile(meshData.sections.data(),
                                   meshData.sectionCount, indexCount));
}

/// Whether one skinned vertex's joints are finite and inside the bone
/// palette, and its weights finite.
bool skin_vertex_valid(const float *joints, const float *weights) noexcept {
  const float paletteBound = static_cast<float>(kMaxSkinPaletteJoints);
  for (std::size_t component = 0U; component < 4U; ++component) {
    if (!std::isfinite(joints[component]) || (joints[component] < 0.0F) ||
        (joints[component] >= paletteBound) ||
        !std::isfinite(weights[component])) {
      return false;
    }
  }
  return true;
}

bool mesh_skin_valid(const CpuMeshData &meshData) noexcept {
  if (!meshData.hasSkin) {
    return true;
  }
  const core::MeshVertexLayout layout =
      core::mesh_vertex_layout(mesh_data_streams(meshData));
  for (std::size_t vertex = 0U; vertex < meshData.vertexCount; ++vertex) {
    const float *base =
        meshData.vertices.data() + (vertex * meshData.strideFloats);
    if (!skin_vertex_valid(base + layout.joints, base + layout.weights)) {
      return false;
    }
  }
  return true;
}

} // namespace

bool mesh_data_valid(const CpuMeshData &meshData) noexcept {
  return mesh_vertices_fit(meshData) && mesh_indices_fit(meshData) &&
         mesh_skin_valid(meshData);
}

// Precondition: caller must own the render context before this call.
namespace {

/// Fills the mesh's object-space bounds from its vertex positions (the
/// first three floats of every vertex).
void compute_mesh_bounds(const float *vertices, std::uint32_t vertexCount,
                         std::size_t strideFloats, bool skinned,
                         GpuMesh *mesh) noexcept {
  if ((vertices == nullptr) || (vertexCount == 0U) || (mesh == nullptr)) {
    return;
  }
  math::Vec3 low(vertices[0], vertices[1], vertices[2]);
  math::Vec3 high = low;
  for (std::uint32_t v = 1U; v < vertexCount; ++v) {
    const float *position =
        vertices + (static_cast<std::size_t>(v) * strideFloats);
    low = math::Vec3(std::min(low.x, position[0]), std::min(low.y, position[1]),
                     std::min(low.z, position[2]));
    high =
        math::Vec3(std::max(high.x, position[0]), std::max(high.y, position[1]),
                   std::max(high.z, position[2]));
  }
  const float widen = skinned ? (1.0F + kSkinnedBoundsMargin) : 1.0F;
  mesh->boundsCenter =
      math::Vec3((low.x + high.x) * 0.5F, (low.y + high.y) * 0.5F,
                 (low.z + high.z) * 0.5F);
  mesh->boundsHalfExtents = math::Vec3((high.x - low.x) * 0.5F * widen,
                                       (high.y - low.y) * 0.5F * widen,
                                       (high.z - low.z) * 0.5F * widen);
}

/// Gives `mesh` `sectionCount` of `sections`, or none given, one section
/// of every index with material slot 0.
void set_mesh_sections(const MeshSections &sections, std::uint32_t sectionCount,
                       GpuMesh *mesh) noexcept {
  if (sectionCount == 0U) {
    mesh->sections[0] = core::MeshAssetSection{0U, mesh->indexCount, 0U};
    mesh->sectionCount = 1U;
    return;
  }
  mesh->sections = sections;
  mesh->sectionCount = sectionCount;
}

} // namespace

bool upload_mesh_data_to_gpu(const CpuMeshData &meshData,
                             GpuMesh *outMesh) noexcept {
  if (outMesh == nullptr) {
    return false;
  }

  *outMesh = GpuMesh{};

  if (!mesh_data_valid(meshData)) {
    core::log_message(core::LogLevel::Error, "renderer",
                      "mesh upload rejected inconsistent CpuMeshData");
    return false;
  }

  // Through the renderer's lifetime, never initialize_render_device: an
  // upload arriving after shutdown -- a late asset request, a caller out
  // of order -- would otherwise bring a device back behind it.
  const RenderDevice *dev = acquire_render_device();
  if (!mesh_upload_device_ready(dev)) {
    return false;
  }

  GpuMesh mesh{};
  mesh.hasUV1 = meshData.hasUV1;
  mesh.hasColor = meshData.hasColor;
  mesh.hasSkin = meshData.hasSkin;
  const MeshStreams streams{meshData.vertices.data(), meshData.vertices.size(),
                            meshData.indices.data(), meshData.indices.size(),
                            mesh_data_streams(meshData)};
  if (!upload_mesh_streams(dev, streams, &mesh, outMesh)) {
    return false;
  }

  mesh.vertexCount = meshData.vertexCount;
  mesh.indexCount = static_cast<std::uint32_t>(meshData.indices.size());
  set_mesh_sections(meshData.sections, meshData.sectionCount, &mesh);
  compute_mesh_bounds(meshData.vertices.data(), meshData.vertexCount,
                      meshData.strideFloats, meshData.hasSkin, &mesh);
  *outMesh = mesh;
  return true;
}

// Precondition: caller must own the render context before this call.
bool build_gpu_mesh_from_data(const float *vertices, std::uint32_t vertexCount,
                              const std::uint32_t *indices,
                              std::uint32_t indexCount, bool hasUVs,
                              GpuMesh *outMesh) noexcept {
  if ((outMesh == nullptr) || (vertexCount == 0U) || (vertices == nullptr)) {
    return false;
  }

  *outMesh = GpuMesh{};

  if (!mesh_indices_in_range(indices, indexCount, vertexCount)) {
    return false;
  }

  // Through the renderer's lifetime, never initialize_render_device: an
  // upload arriving after shutdown -- a late asset request, a caller out
  // of order -- would otherwise bring a device back behind it.
  const RenderDevice *dev = acquire_render_device();
  if (!mesh_upload_device_ready(dev)) {
    return false;
  }
  if ((indexCount > 0U) && (indices == nullptr)) {
    return false;
  }
  const std::uint32_t streamBits = hasUVs ? core::kMeshStreamTexCoord0 : 0U;
  const std::size_t strideFloats =
      core::mesh_vertex_layout(streamBits).strideFloats;

  GpuMesh mesh{};
  const MeshStreams streams{
      vertices, static_cast<std::size_t>(vertexCount) * strideFloats, indices,
      indexCount, streamBits};
  if (!upload_mesh_streams(dev, streams, &mesh, outMesh)) {
    return false;
  }

  mesh.vertexCount = vertexCount;
  mesh.indexCount = indexCount;
  set_mesh_sections(MeshSections{}, 0U, &mesh);
  compute_mesh_bounds(vertices, vertexCount, strideFloats, false, &mesh);
  *outMesh = mesh;
  return true;
}

// Precondition: caller must own the render context before this call.
void unload_mesh(GpuMesh *mesh) noexcept {
  if (mesh == nullptr) {
    return;
  }

  if ((mesh->geometry == kInvalidDeviceGeometry) &&
      (mesh->vertexBuffer == kInvalidDeviceBuffer) &&
      (mesh->indexBuffer == kInvalidDeviceBuffer)) {
    *mesh = GpuMesh{};
    return;
  }

  const RenderDevice *dev = render_device();
  if (dev != nullptr) {
    delete_mesh_resources(dev, mesh);
  } else {
    *mesh = GpuMesh{};
  }
}

MeshHandle register_gpu_mesh(GpuMeshRegistry *registry,
                             const GpuMesh &mesh) noexcept {
  if (registry == nullptr) {
    return kInvalidMeshHandle;
  }

  for (std::size_t i = 1U; i < registry->meshes.size(); ++i) {
    if (!registry->occupied[i]) {
      registry->meshes[i] = mesh;
      registry->occupied[i] = true;
      // Slot generations start at 1 (0 is the "never used" storage default
      // and also the codec's invalid sentinel), matching TextureSlot.
      if (registry->generations[i] == 0U) {
        registry->generations[i] = 1U;
      }
      return mesh_handle_detail::make_handle(i, registry->generations[i]);
    }
  }

  return kInvalidMeshHandle;
}

const GpuMesh *lookup_gpu_mesh(const GpuMeshRegistry *registry,
                               renderer::MeshHandle handle) noexcept {
  if ((registry == nullptr) || (handle == kInvalidMeshHandle)) {
    return nullptr;
  }

  const std::uint32_t slot = mesh_handle_detail::slot_index(handle);
  const std::uint32_t generation = mesh_handle_detail::generation(handle);
  if ((slot == 0U) || (slot >= registry->meshes.size()) ||
      (generation == 0U)) {
    return nullptr;
  }

  if (!registry->occupied[slot] || (registry->generations[slot] != generation)) {
    return nullptr;
  }

  return &registry->meshes[slot];
}

void unload_gpu_mesh(GpuMeshRegistry *registry, MeshHandle handle) noexcept {
  if ((registry == nullptr) || (handle == kInvalidMeshHandle)) {
    return;
  }

  const std::uint32_t slot = mesh_handle_detail::slot_index(handle);
  const std::uint32_t generation = mesh_handle_detail::generation(handle);
  if ((slot == 0U) || (slot >= registry->meshes.size()) ||
      (generation == 0U)) {
    return;
  }

  if (!registry->occupied[slot] || (registry->generations[slot] != generation)) {
    return;
  }

  unload_mesh(&registry->meshes[slot]);
  registry->occupied[slot] = false;
  registry->meshes[slot] = GpuMesh{};
  // Bump the generation on release so any handle still pointing at this
  // slot fails lookup instead of aliasing the next mesh loaded here.
  registry->generations[slot] =
      mesh_handle_detail::next_generation(registry->generations[slot]);
}

} // namespace engine::renderer
