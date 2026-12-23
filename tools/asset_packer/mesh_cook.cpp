// Implements glTF mesh cooking: primitive extraction, mesh/metadata file
// writing, collision hull cooking, and dependency collection.

#include "packer_shared.h"

#include <array>
#include <cmath>
#include <cstddef>
#include <cstdint>
#include <cstdio>
#include <cstring>
#include <filesystem>
#include <string>
#include <system_error>
#include <vector>

#include "engine/content/cook_contract.h"
#include "engine/core/atomic_file.h"
#include "engine/core/hash.h"
#include "engine/core/json.h"
#include "engine/core/mesh_asset.h"
#include "engine/math/vec3.h"
#include "engine/physics/collider.h"
#include "engine/physics/convex_hull.h"
#include "gltf_bounds.h"
#include "source_contents_record.h"

std::uint32_t primitive_streams(const PrimitiveData &data) {
  std::uint32_t streams = 0U;
  if (data.hasUVs || data.hasSkin) {
    streams |= engine::core::kMeshStreamTexCoord0;
  }
  if (data.hasUV1) {
    streams |= engine::core::kMeshStreamTexCoord1;
  }
  if (data.hasColor) {
    streams |= engine::core::kMeshStreamColor;
  }
  if (data.hasSkin) {
    streams |= engine::core::kMeshStreamSkin;
  }
  return streams;
}

std::uint32_t section_count(const PrimitiveData &data) {
  return data.sections.empty()
             ? 1U
             : static_cast<std::uint32_t>(data.sections.size());
}

std::string interleaved_layout_name(std::uint32_t streams) {
  std::string name = "position_normal";
  if ((streams & engine::core::kMeshStreamTexCoord0) != 0U) {
    name += "_texcoord";
  }
  if ((streams & engine::core::kMeshStreamTexCoord1) != 0U) {
    name += "_texcoord1";
  }
  if ((streams & engine::core::kMeshStreamColor) != 0U) {
    name += "_color";
  }
  if ((streams & engine::core::kMeshStreamSkin) != 0U) {
    name += "_joints_weights";
  }
  return name;
}

namespace {

/// Copies `count` floats of one stream from `from` at `fromOffset` to `to`
/// at `toOffset`, or writes `fill` there when the source lacks it.
void copy_stream(const float *from, std::uint32_t fromOffset, float *to,
                 std::uint32_t toOffset, std::uint32_t count, float fill) {
  if (toOffset == engine::core::kMeshStreamAbsent) {
    return;
  }
  for (std::uint32_t c = 0U; c < count; ++c) {
    to[toOffset + c] = (fromOffset == engine::core::kMeshStreamAbsent)
                           ? fill
                           : from[fromOffset + c];
  }
}

/// Appends `part`'s vertices to `out`, laid out as `layout`.
void append_vertices(const PrimitiveData &part,
                     const engine::core::MeshVertexLayout &layout,
                     PrimitiveData *out) {
  const engine::core::MeshVertexLayout from =
      engine::core::mesh_vertex_layout(primitive_streams(part));
  const std::size_t vertices =
      part.interleavedVertices.size() / from.strideFloats;
  for (std::size_t v = 0U; v < vertices; ++v) {
    const float *source =
        part.interleavedVertices.data() + (v * from.strideFloats);
    const std::size_t base = out->interleavedVertices.size();
    out->interleavedVertices.resize(base + layout.strideFloats, 0.0F);
    float *target = out->interleavedVertices.data() + base;
    copy_stream(source, 0U, target, 0U, 6U, 0.0F);
    copy_stream(source, from.texCoord0, target, layout.texCoord0, 2U, 0.0F);
    copy_stream(source, from.texCoord1, target, layout.texCoord1, 2U, 0.0F);
    copy_stream(source, from.color, target, layout.color, 4U, 1.0F);
    copy_stream(source, from.joints, target, layout.joints, 4U, 0.0F);
    copy_stream(source, from.weights, target, layout.weights, 4U, 0.0F);
  }
}

/// Whether every part is skinned or none is; prints the reason when not.
bool skins_agree(const std::vector<PrimitiveData> &parts) {
  for (const PrimitiveData &part : parts) {
    if (part.hasSkin != parts.front().hasSkin) {
      std::fprintf(stderr, "error: a mesh whose primitives are skinned and "
                           "unskinned cannot cook as one mesh of sections\n");
      return false;
    }
  }
  return true;
}

} // namespace

bool combine_primitives(const std::vector<PrimitiveData> &parts,
                        const std::vector<std::uint32_t> &slots,
                        PrimitiveData *out) {
  if ((out == nullptr) || parts.empty() || (slots.size() != parts.size()) ||
      (parts.size() > engine::core::kMaxMeshSections)) {
    std::fprintf(stderr,
                 "error: a mesh of %zu primitives cannot cook as one "
                 "mesh of at most %u sections\n",
                 parts.size(), engine::core::kMaxMeshSections);
    return false;
  }
  if (!skins_agree(parts)) {
    return false;
  }
  *out = PrimitiveData{};
  for (const PrimitiveData &part : parts) {
    out->hasUVs = out->hasUVs || part.hasUVs;
    out->hasUV1 = out->hasUV1 || part.hasUV1;
    out->hasColor = out->hasColor || part.hasColor;
  }
  out->hasSkin = parts.front().hasSkin;
  const engine::core::MeshVertexLayout layout =
      engine::core::mesh_vertex_layout(primitive_streams(*out));
  for (std::size_t i = 0U; i < parts.size(); ++i) {
    const PrimitiveData &part = parts[i];
    const auto base = static_cast<std::uint32_t>(
        out->interleavedVertices.size() / layout.strideFloats);
    const auto first = static_cast<std::uint32_t>(out->indices.size());
    append_vertices(part, layout, out);
    const std::size_t vertices =
        part.interleavedVertices.size() / primitive_stride_floats(part);
    if (part.indices.empty()) {
      for (std::size_t v = 0U; v < vertices; ++v) {
        out->indices.push_back(base + static_cast<std::uint32_t>(v));
      }
    }
    for (const std::uint32_t index : part.indices) {
      out->indices.push_back(base + index);
    }
    out->sections.push_back(engine::core::MeshAssetSection{
        first, static_cast<std::uint32_t>(out->indices.size()) - first,
        slots[i]});
  }
  return true;
}

std::size_t primitive_stride_floats(const PrimitiveData &data) {
  return engine::core::mesh_vertex_layout(primitive_streams(data)).strideFloats;
}

void apply_up_axis_to_primitive(PrimitiveData *data, int upAxis) {
  if ((data == nullptr) || ((upAxis != 0) && (upAxis != 2))) {
    return; // 1 = already Y-up; unknown values are ignored upstream.
  }

  const std::size_t strideFloats = primitive_stride_floats(*data);
  const std::size_t vertexCount =
      data->interleavedVertices.size() / strideFloats;
  for (std::size_t i = 0U; i < vertexCount; ++i) {
    const std::size_t base = i * strideFloats;
    // Positions at 0-2 and normals at 3-5 rotate identically; both maps
    // are proper rotations (determinant +1) so winding is preserved.
    for (std::size_t offset = 0U; offset <= 3U; offset += 3U) {
      float &x = data->interleavedVertices[base + offset + 0U];
      float &y = data->interleavedVertices[base + offset + 1U];
      float &z = data->interleavedVertices[base + offset + 2U];
      if (upAxis == 2) {
        // Z-up source to Y-up: rotate -90 degrees about X.
        const float oldY = y;
        y = z;
        z = -oldY;
      } else {
        // X-up source to Y-up: rotate +90 degrees about Z.
        const float oldX = x;
        x = -y;
        y = oldX;
      }
    }
  }
}

void generate_normals_for_primitive(PrimitiveData *data) {
  if (data == nullptr) {
    return;
  }

  const std::size_t strideFloats = primitive_stride_floats(*data);
  const std::size_t vertexCount =
      data->interleavedVertices.size() / strideFloats;
  if (vertexCount == 0U) {
    return;
  }

  for (std::size_t i = 0U; i < vertexCount; ++i) {
    const std::size_t base = i * strideFloats;
    data->interleavedVertices[base + 3U] = 0.0F;
    data->interleavedVertices[base + 4U] = 0.0F;
    data->interleavedVertices[base + 5U] = 0.0F;
  }

  // Area-weighted accumulation: each triangle adds its unnormalized
  // cross product to its three corners; sequential triples when the
  // primitive is unindexed.
  const std::size_t triangleCount = data->indices.empty()
                                        ? (vertexCount / 3U)
                                        : (data->indices.size() / 3U);
  for (std::size_t t = 0U; t < triangleCount; ++t) {
    std::uint32_t corners[3] = {};
    for (std::size_t c = 0U; c < 3U; ++c) {
      corners[c] = data->indices.empty()
                       ? static_cast<std::uint32_t>((t * 3U) + c)
                       : data->indices[(t * 3U) + c];
      if (corners[c] >= vertexCount) {
        return; // Malformed index; leave zeroed rather than read OOB.
      }
    }

    const float *a = &data->interleavedVertices[corners[0] * strideFloats];
    const float *b = &data->interleavedVertices[corners[1] * strideFloats];
    const float *c = &data->interleavedVertices[corners[2] * strideFloats];
    const float e1[3] = {b[0] - a[0], b[1] - a[1], b[2] - a[2]};
    const float e2[3] = {c[0] - a[0], c[1] - a[1], c[2] - a[2]};
    const float normal[3] = {(e1[1] * e2[2]) - (e1[2] * e2[1]),
                             (e1[2] * e2[0]) - (e1[0] * e2[2]),
                             (e1[0] * e2[1]) - (e1[1] * e2[0])};
    for (const std::uint32_t corner : corners) {
      float *out = &data->interleavedVertices[(corner * strideFloats) + 3U];
      out[0] += normal[0];
      out[1] += normal[1];
      out[2] += normal[2];
    }
  }

  for (std::size_t i = 0U; i < vertexCount; ++i) {
    float *normal = &data->interleavedVertices[(i * strideFloats) + 3U];
    const float lengthSquared = (normal[0] * normal[0]) +
                                (normal[1] * normal[1]) +
                                (normal[2] * normal[2]);
    if (lengthSquared > 0.0F) {
      const float inverseLength = 1.0F / std::sqrt(lengthSquared);
      normal[0] *= inverseLength;
      normal[1] *= inverseLength;
      normal[2] *= inverseLength;
    } else {
      normal[1] = 1.0F; // Degenerate-only vertex: any unit vector works.
    }
  }
}

void apply_scale_to_primitive(PrimitiveData *data, float scaleFactor) {
  if ((data == nullptr) || (scaleFactor == 1.0F)) {
    return;
  }

  const std::size_t strideFloats = primitive_stride_floats(*data);
  const std::size_t vertexCount =
      data->interleavedVertices.size() / strideFloats;
  for (std::size_t i = 0U; i < vertexCount; ++i) {
    const std::size_t base = i * strideFloats;
    data->interleavedVertices[base + 0U] *= scaleFactor;
    data->interleavedVertices[base + 1U] *= scaleFactor;
    data->interleavedVertices[base + 2U] *= scaleFactor;
    // Normals are direction vectors — do not scale.
  }
}

const cgltf_accessor *find_attribute_accessor(const cgltf_primitive *primitive,
                                              cgltf_attribute_type type,
                                              cgltf_int set) {
  if (primitive == nullptr) {
    return nullptr;
  }

  for (cgltf_size i = 0; i < primitive->attributes_count; ++i) {
    const cgltf_attribute &attribute = primitive->attributes[i];
    if ((attribute.type == type) && (attribute.index == set) &&
        (attribute.data != nullptr)) {
      return attribute.data;
    }
  }

  return nullptr;
}

namespace {

/// The accessors of one primitive's attributes, null where it has none.
struct PrimitiveAccessors final {
  const cgltf_accessor *positions = nullptr;
  const cgltf_accessor *normals = nullptr;
  const cgltf_accessor *texcoords = nullptr;
  const cgltf_accessor *texcoords1 = nullptr;
  const cgltf_accessor *colors = nullptr;
  const cgltf_accessor *joints = nullptr;
  const cgltf_accessor *weights = nullptr;
};

/// Whether `accessor` holds a `type` value for each of `count` vertices.
bool per_vertex(const cgltf_accessor *accessor, cgltf_type type,
                cgltf_size count) {
  return (accessor != nullptr) && (accessor->type == type) &&
         (accessor->count == count);
}

PrimitiveAccessors find_accessors(const cgltf_primitive *primitive) {
  PrimitiveAccessors found{};
  found.positions =
      find_attribute_accessor(primitive, cgltf_attribute_type_position, 0);
  found.normals =
      find_attribute_accessor(primitive, cgltf_attribute_type_normal, 0);
  found.texcoords =
      find_attribute_accessor(primitive, cgltf_attribute_type_texcoord, 0);
  found.texcoords1 =
      find_attribute_accessor(primitive, cgltf_attribute_type_texcoord, 1);
  found.colors =
      find_attribute_accessor(primitive, cgltf_attribute_type_color, 0);
  found.joints =
      find_attribute_accessor(primitive, cgltf_attribute_type_joints, 0);
  found.weights =
      find_attribute_accessor(primitive, cgltf_attribute_type_weights, 0);
  return found;
}

/// Checks the position and normal accessors; false, with the reason
/// printed, when the primitive cannot cook.
bool positions_and_normals_cook(const PrimitiveAccessors &found,
                                bool allowMissingNormals) {
  // A missing NORMAL accessor is acceptable only when the caller will
  // generate normals afterwards; the fields stay zero-initialized until
  // then (generateNormals exists for sources without normals).
  if ((found.positions == nullptr) ||
      ((found.normals == nullptr) && !allowMissingNormals)) {
    std::fprintf(stderr,
                 "error: primitive must have POSITION and NORMAL accessors\n");
    return false;
  }
  if ((found.positions->type != cgltf_type_vec3) ||
      ((found.normals != nullptr) &&
       (found.normals->type != cgltf_type_vec3))) {
    std::fprintf(stderr, "error: POSITION and NORMAL must be vec3\n");
    return false;
  }
  if ((found.normals != nullptr) &&
      (found.positions->count != found.normals->count)) {
    std::fprintf(stderr,
                 "error: POSITION and NORMAL vertex counts do not match\n");
    return false;
  }
  return true;
}

/// Sets which optional streams `found` gives every vertex of.
void detect_streams(const PrimitiveAccessors &found,
                    const std::vector<std::uint32_t> *jointRemap,
                    PrimitiveData *outData) {
  const cgltf_size count = found.positions->count;
  outData->hasUVs = per_vertex(found.texcoords, cgltf_type_vec2, count);
  outData->hasUV1 = per_vertex(found.texcoords1, cgltf_type_vec2, count);
  outData->hasColor = per_vertex(found.colors, cgltf_type_vec4, count) ||
                      per_vertex(found.colors, cgltf_type_vec3, count);
  outData->hasSkin = (jointRemap != nullptr) &&
                     per_vertex(found.joints, cgltf_type_vec4, count) &&
                     per_vertex(found.weights, cgltf_type_vec4, count);
}

/// Reads vertex `i`'s position and normal into `out`; false, with the
/// reason printed, when either fails to decode or is not finite.
bool read_position_normal(const PrimitiveAccessors &found, std::size_t i,
                          float *out) {
  std::array<float, 3U> position{};
  std::array<float, 3U> normal{};
  const auto at = static_cast<cgltf_size>(i);
  if (!cgltf_accessor_read_float(found.positions, at, position.data(),
                                 position.size()) ||
      ((found.normals != nullptr) &&
       !cgltf_accessor_read_float(found.normals, at, normal.data(),
                                  normal.size()))) {
    std::fprintf(stderr, "error: failed to decode vertex attributes\n");
    return false;
  }
  // A non-finite position is not a mesh: it would be cast to int by the
  // thumbnail rasterizer (undefined) and fed to the hull builder.
  for (std::size_t c = 0U; c < 3U; ++c) {
    if (!std::isfinite(position[c]) || !std::isfinite(normal[c])) {
      std::fprintf(stderr,
                   "error: vertex %zu has a non-finite position or normal\n",
                   i);
      return false;
    }
    out[c] = position[c];
    out[3U + c] = normal[c];
  }
  return true;
}

/// Reads `floats` components of vertex `i` from `accessor` into `out`;
/// a vec3 colour gets alpha 1. False, with `what` printed, on failure.
bool read_stream(const cgltf_accessor *accessor, std::size_t i,
                 std::size_t floats, float *out, const char *what) {
  std::array<float, 4U> value{0.0F, 0.0F, 0.0F, 1.0F};
  const cgltf_size components = cgltf_num_components(accessor->type);
  if (!cgltf_accessor_read_float(accessor, static_cast<cgltf_size>(i),
                                 value.data(), components)) {
    std::fprintf(stderr, "error: failed to decode %s attributes\n", what);
    return false;
  }
  for (std::size_t c = 0U; c < floats; ++c) {
    out[c] = value[c];
  }
  return true;
}

/// Reads vertex `i`'s joints, remapped to the skeleton's order, and its
/// weights, normalized to sum to 1, into `joints` and `weights`.
bool read_skin(const PrimitiveAccessors &found, std::size_t i,
               const std::vector<std::uint32_t> &jointRemap, float *joints,
               float *weights) {
  std::array<cgltf_uint, 4U> jointIndices{};
  std::array<float, 4U> jointWeights{};
  const auto at = static_cast<cgltf_size>(i);
  if (!cgltf_accessor_read_uint(found.joints, at, jointIndices.data(),
                                jointIndices.size()) ||
      !cgltf_accessor_read_float(found.weights, at, jointWeights.data(),
                                 jointWeights.size())) {
    std::fprintf(stderr, "error: failed to decode skin attributes\n");
    return false;
  }
  const float weightSum =
      jointWeights[0U] + jointWeights[1U] + jointWeights[2U] + jointWeights[3U];
  for (std::size_t c = 0U; c < 4U; ++c) {
    const auto joint = static_cast<std::uint32_t>(jointIndices[c]);
    if (joint >= jointRemap.size()) {
      std::fprintf(stderr, "error: vertex joint index out of range\n");
      return false;
    }
    joints[c] = static_cast<float>(jointRemap[joint]);
    weights[c] = (weightSum > 0.0F) ? (jointWeights[c] / weightSum) : 0.0F;
  }
  return true;
}

/// Reads every stream of vertex `i` into `vertex`, laid out as `layout`.
bool read_vertex(const PrimitiveAccessors &found, std::size_t i,
                 const PrimitiveData &data,
                 const engine::core::MeshVertexLayout &layout,
                 const std::vector<std::uint32_t> *jointRemap, float *vertex) {
  if (!read_position_normal(found, i, vertex)) {
    return false;
  }
  if (data.hasUVs &&
      !read_stream(found.texcoords, i, 2U, vertex + layout.texCoord0, "UV")) {
    return false;
  }
  if (data.hasUV1 && !read_stream(found.texcoords1, i, 2U,
                                  vertex + layout.texCoord1, "second UV")) {
    return false;
  }
  if (data.hasColor &&
      !read_stream(found.colors, i, 4U, vertex + layout.color, "colour")) {
    return false;
  }
  return !data.hasSkin ||
         read_skin(found, i, *jointRemap, vertex + layout.joints,
                   vertex + layout.weights);
}

/// Reads the primitive's indices into `outData`, checking each addresses
/// one of `vertexCount` vertices.
bool read_indices(const cgltf_accessor *indices, cgltf_size vertexCount,
                  PrimitiveData *outData) {
  if (indices == nullptr) {
    return true;
  }
  if (!accessor_count_is_cookable(indices, 1U, "index")) {
    return false;
  }
  const auto indexCount = static_cast<std::size_t>(indices->count);
  outData->indices.assign(indexCount, 0U);
  for (std::size_t i = 0U; i < indexCount; ++i) {
    const auto index = static_cast<cgltf_uint>(
        cgltf_accessor_read_index(indices, static_cast<cgltf_size>(i)));
    if (index >= vertexCount) {
      std::fprintf(stderr, "error: index out of range\n");
      return false;
    }
    outData->indices[i] = static_cast<std::uint32_t>(index);
  }
  return true;
}

} // namespace

bool extract_primitive(const cgltf_primitive *primitive, PrimitiveData *outData,
                       const std::vector<std::uint32_t> *jointRemap,
                       bool allowMissingNormals) {
  if ((primitive == nullptr) || (outData == nullptr)) {
    return false;
  }

  // The cooked format and the index/normal pipeline assume triangle
  // lists; other modes would cook silently wrong geometry.
  if (primitive->type != cgltf_primitive_type_triangles) {
    std::fprintf(stderr,
                 "error: primitive mode %d unsupported — only triangle "
                 "lists cook\n",
                 static_cast<int>(primitive->type));
    return false;
  }

  const PrimitiveAccessors found = find_accessors(primitive);
  if (!positions_and_normals_cook(found, allowMissingNormals)) {
    return false;
  }
  detect_streams(found, jointRemap, outData);
  const engine::core::MeshVertexLayout layout =
      engine::core::mesh_vertex_layout(primitive_streams(*outData));
  if (!accessor_count_is_cookable(found.positions, layout.strideFloats,
                                  "POSITION")) {
    return false;
  }

  const auto vertexCount = static_cast<std::size_t>(found.positions->count);
  outData->interleavedVertices.assign(vertexCount * layout.strideFloats, 0.0F);
  for (std::size_t i = 0U; i < vertexCount; ++i) {
    float *vertex = outData->interleavedVertices.data() +
                    (i * static_cast<std::size_t>(layout.strideFloats));
    if (!read_vertex(found, i, *outData, layout, jointRemap, vertex)) {
      return false;
    }
  }
  return read_indices(primitive->indices, found.positions->count, outData);
}

/// Writes mesh file data.
bool write_mesh_file(const char *outputPath, const PrimitiveData &data) {
  if (outputPath == nullptr) {
    return false;
  }

  const std::size_t strideFloats = primitive_stride_floats(data);
  if ((data.interleavedVertices.size() % strideFloats) != 0U) {
    std::fprintf(stderr, "error: interleaved vertex buffer is invalid\n");
    return false;
  }

  const std::size_t vertexCount =
      data.interleavedVertices.size() / strideFloats;
  if (vertexCount > static_cast<std::size_t>(UINT32_MAX) ||
      (data.indices.size() > static_cast<std::size_t>(UINT32_MAX))) {
    std::fprintf(stderr, "error: mesh exceeds supported format limits\n");
    return false;
  }

  // Without a section table, one section of every index: a primitive is
  // drawn with one material.
  const std::uint32_t streams = primitive_streams(data);
  const std::uint32_t sectionCount = section_count(data);
  engine::core::MeshAssetHeader header{};
  header.magic = engine::core::kMeshAssetMagic;
  header.version = engine::core::mesh_file_version(streams, sectionCount);
  header.vertexCount = static_cast<std::uint32_t>(vertexCount);
  header.indexCount = static_cast<std::uint32_t>(data.indices.size());
  const engine::core::MeshAssetStreams streamBlock{streams, sectionCount};
  const std::vector<engine::core::MeshAssetSection> sections =
      data.sections.empty()
          ? std::vector<engine::core::MeshAssetSection>{{0U, header.indexCount,
                                                         0U}}
          : data.sections;
  if (!engine::core::mesh_sections_tile(sections.data(), sectionCount,
                                        header.indexCount)) {
    std::fprintf(stderr,
                 "error: the mesh's sections do not tile its indices\n");
    return false;
  }
  const bool sectioned = (header.version == engine::core::kMeshAssetVersion4);

  // Streamed atomic commit: chunks go straight to the
  // staged temporary, so the resident payload is never double-buffered.
  const std::size_t vertexBytes =
      data.interleavedVertices.size() * sizeof(float);
  const std::size_t indexBytes = data.indices.size() * sizeof(std::uint32_t);
  engine::core::AtomicFileWriter writer{};
  bool ok = writer.begin(outputPath) && writer.write(&header, sizeof(header));
  if (ok && sectioned) {
    ok = writer.write(&streamBlock, sizeof(streamBlock)) &&
         writer.write(sections.data(),
                      sections.size() * sizeof(engine::core::MeshAssetSection));
  }
  if (ok && (vertexBytes > 0U)) {
    ok = writer.write(data.interleavedVertices.data(), vertexBytes);
  }
  if (ok && (indexBytes > 0U)) {
    ok = writer.write(data.indices.data(), indexBytes);
  }
  if (!ok || !writer.commit()) {
    std::fprintf(stderr, "error: failed to write output file: %s\n",
                 outputPath);
    return false;
  }
  return true;
}

/// Writes metadata file data.
bool write_metadata_file(
    const char *inputPath, const char *outputPath, const PrimitiveData &data,
    std::uint64_t sourceHash, const std::vector<DependencyDigest> &dependencies,
    const ImportSettings &importSettings,
    const engine::tools::SourceContentsRecord *contents) {
  if ((inputPath == nullptr) || (outputPath == nullptr)) {
    return false;
  }

  char metadataPath[512] = {};
  const int pathResult = std::snprintf(metadataPath, sizeof(metadataPath),
                                       "%s.cookmeta", outputPath);
  if ((pathResult <= 0) ||
      (pathResult >= static_cast<int>(sizeof(metadataPath)))) {
    return false;
  }

  const std::size_t vertexCount =
      data.interleavedVertices.size() / primitive_stride_floats(data);
  const std::size_t indexCount = data.indices.size();

  std::uint64_t outputFileSize = 0ULL;
  {
    FILE *outputCheck = nullptr;
#ifdef _WIN32
    if (fopen_s(&outputCheck, outputPath, "rb") != 0) {
      outputCheck = nullptr;
    }
#else
    outputCheck = std::fopen(outputPath, "rb");
#endif
    if (outputCheck != nullptr) {
      std::fseek(outputCheck, 0, SEEK_END);
      outputFileSize = static_cast<std::uint64_t>(std::ftell(outputCheck));
      std::fclose(outputCheck);
    }
  }

  const engine::core::HexU64 sourceHashText = engine::core::hex_u64(sourceHash);

  engine::core::JsonWriter writer{};
  writer.begin_object();
  // Paths relative to the record's directory, as the stamp beside it
  // records them, so neither the working directory of this cook nor a
  // later move of the whole set changes what they name.
  writer.write_uint("schemaVersion", engine::content::kCookedRecordSchema);
  writer.write_string("assetId", sourceHashText.text);
  writer.write_string("typeTag", "mesh");
  const std::string portableSource = cook_record_path(outputPath, inputPath);
  const std::string portableOutput = cook_record_path(outputPath, outputPath);
  writer.write_string("source", portableSource.c_str());
  writer.write_string("output", portableOutput.c_str());
  writer.write_string("assetFormat", "engine.mesh");
  writer.write_uint("assetFormatVersion",
                    engine::core::mesh_file_version(primitive_streams(data),
                                                    section_count(data)));
  writer.write_string("sourceContentHash", sourceHashText.text);
  writer.write_uint64("fileSize", outputFileSize);
  writer.write_uint64("vertexCount", static_cast<std::uint64_t>(vertexCount));
  writer.write_uint64("indexCount", static_cast<std::uint64_t>(indexCount));
  writer.begin_array("tags");
  writer.end_array();
  writer.begin_array("dependencies");
  for (const DependencyDigest &dependency : dependencies) {
    const std::string portableDependency =
        cook_record_path(outputPath, dependency.path);
    writer.begin_object();
    writer.write_string("path", portableDependency.c_str());
    writer.write_string("hash", engine::core::hex_u64(dependency.hash).text);
    writer.end_object();
  }
  writer.end_array();

  writer.write_key("importSettings");
  writer.begin_object();
  // Signed, as the settings are: a negative index written unsigned read
  // back as 18446744073709551615.
  writer.write_int64("meshIndex", importSettings.meshIndex);
  writer.write_int64("primitiveIndex", importSettings.primitiveIndex);
  writer.write_float("scaleFactor", importSettings.scaleFactor);
  writer.write_int64("upAxis", importSettings.upAxis);
  writer.write_bool("generateNormals", importSettings.generateNormals);
  // Only when on, so a .cookmeta of a cook with it off, as every cook was
  // before the setting, is unchanged, and its absence always means off
  // (content::identify_assets recovers it so).
  if (importSettings.importAllPrimitives) {
    writer.write_bool("importAllPrimitives", true);
  }
  if (importSettings.primitivesAsSections) {
    writer.write_bool("primitivesAsSections", true);
  }
  // The layout write_mesh_file wrote, its streams in interleaved order: a
  // skinned mesh always has texcoords, whether the source had UVs or not.
  writer.write_string("interleavedLayout",
                      interleaved_layout_name(primitive_streams(data)).c_str());
  writer.end_object();
  if (contents != nullptr) {
    engine::tools::write_source_contents(writer, *contents);
  }
  writer.end_object();

  return writer.ok() &&
         write_text_file(metadataPath, writer.result(), writer.result_size());
}

bool cook_and_write_convex_hull(const char *outputPath,
                                const PrimitiveData &data) {
  if (outputPath == nullptr) {
    return false;
  }

  char hullPath[512] = {};
  const int pathLen =
      std::snprintf(hullPath, sizeof(hullPath), "%s.hull", outputPath);
  if ((pathLen <= 0) || (pathLen >= static_cast<int>(sizeof(hullPath)))) {
    return false;
  }

  // Structurally hull-less geometry is not a cook failure — the mesh is
  // valid without a sidecar — but a hull from an earlier cook of this
  // asset must not survive under the fresh stamp, so the stale sidecar
  // is removed and a failed removal blocks the commit marker.
  auto removeStaleHull = [&hullPath]() {
    std::error_code removeError{};
    std::filesystem::remove(hullPath, removeError);
    if (removeError) {
      std::fprintf(stderr, "error: failed to remove stale hull sidecar: %s\n",
                   hullPath);
      return false;
    }
    return true;
  };

  const std::size_t strideFloats = primitive_stride_floats(data);
  const std::size_t vertexCount =
      data.interleavedVertices.size() / strideFloats;
  if (vertexCount < 4U) {
    std::fprintf(stderr,
                 "warning: no convex hull for %s: %zu vertices are too few\n",
                 outputPath, vertexCount);
    return removeStaleHull();
  }

  std::vector<engine::math::Vec3> positions(vertexCount);
  for (std::size_t i = 0U; i < vertexCount; ++i) {
    const std::size_t base = i * strideFloats;
    positions[i] = engine::math::Vec3(data.interleavedVertices[base + 0U],
                                      data.interleavedVertices[base + 1U],
                                      data.interleavedVertices[base + 2U]);
  }

  engine::physics::ConvexHullData hull{};
  if (!engine::physics::build_convex_hull(positions.data(), vertexCount,
                                          hull)) {
    // Degenerate geometry cannot produce a hull; the cook proceeds
    // without the sidecar, matching the too-few-vertices skip above.
    std::fprintf(stderr,
                 "warning: no convex hull for %s: its vertices enclose no "
                 "volume\n",
                 outputPath);
    return removeStaleHull();
  }

  // Header: magic (4 bytes) + planeCount (4) + vertexCount (4) + localCenter
  // (12) + localHalfExtents (12) = 36 bytes; then 16-byte planes and
  // 12-byte vertices. Assembled in memory and committed atomically so an
  // interrupted cook cannot leave a truncated hull.
  constexpr std::uint32_t kHullMagic = 0x48554C4CU; // 'HULL'
  const std::uint32_t planeCount32 =
      static_cast<std::uint32_t>(hull.planeCount);
  const std::uint32_t vertCount32 =
      static_cast<std::uint32_t>(hull.vertexCount);

  engine::core::AtomicFileWriter writer{};
  bool ok = writer.begin(hullPath) && writer.write(&kHullMagic, 4U) &&
            writer.write(&planeCount32, 4U) && writer.write(&vertCount32, 4U) &&
            writer.write(&hull.localCenter, sizeof(float) * 3U) &&
            writer.write(&hull.localHalfExtents, sizeof(float) * 3U);
  for (std::size_t i = 0U; ok && (i < hull.planeCount); ++i) {
    ok = writer.write(&hull.planes[i].normal, sizeof(float) * 3U) &&
         writer.write(&hull.planes[i].distance, sizeof(float));
  }
  for (std::size_t i = 0U; ok && (i < hull.vertexCount); ++i) {
    ok = writer.write(&hull.vertices[i], sizeof(float) * 3U);
  }

  if (!ok || !writer.commit()) {
    std::fprintf(stderr, "error: failed to write hull data\n");
    return false;
  }

  std::printf("cooked convex hull: planes=%u vertices=%u -> %s\n", planeCount32,
              vertCount32, hullPath);
  return true;
}


bool resolve_image_path(const char *inputPath, const char *imageUri,
                        char *outPath, std::size_t outPathSize) {
  if ((inputPath == nullptr) || (imageUri == nullptr) || (outPath == nullptr) ||
      (outPathSize == 0U)) {
    return false;
  }

  const char *lastSlash = std::strrchr(inputPath, '/');
  const char *lastBackslash = std::strrchr(inputPath, '\\');
  const char *sep = lastSlash;
  if ((lastBackslash != nullptr) &&
      ((sep == nullptr) || (lastBackslash > sep))) {
    sep = lastBackslash;
  }

  if (sep != nullptr) {
    const std::size_t dirLen = static_cast<std::size_t>(sep - inputPath) + 1U;
    const std::size_t uriLen = std::strlen(imageUri);
    if ((dirLen + uriLen) >= outPathSize) {
      return false;
    }
    std::memcpy(outPath, inputPath, dirLen);
    std::memcpy(outPath + dirLen, imageUri, uriLen);
    outPath[dirLen + uriLen] = '\0';
  } else {
    const std::size_t uriLen = std::strlen(imageUri);
    if (uriLen >= outPathSize) {
      return false;
    }
    std::memcpy(outPath, imageUri, uriLen);
    outPath[uriLen] = '\0';
  }
  return true;
}

namespace {

/// Whether a file that a glTF names, `path`, is not there but may come to be:
/// nothing has the name, and a line of a stamp can hold it.
bool is_awaited(const char *path) {
  std::error_code ec{};
  return (std::filesystem::status(std::filesystem::path(path), ec).type() ==
          std::filesystem::file_type::not_found) &&
         (std::strpbrk(path, "\r\n") == nullptr);
}

} // namespace

/// Extracts validated glTF dependencies and cookstamp digests.
bool extract_gltf_dependencies(const cgltf_data *data, const char *inputPath,
                               std::uint64_t meshAssetId,
                               engine::tools::DependencyGraph *graph,
                               std::vector<DependencyDigest> *autoDepDigests) {
  if ((data == nullptr) || (inputPath == nullptr) || (graph == nullptr)) {
    return false;
  }

  std::unordered_set<const cgltf_image *> seenImages{};
  bool graphValid = true;

  // Registers one external file (image or buffer payload) in the graph
  // and the digest list so edits to it force a recook.
  auto addExternalFile = [&](const char *uri) {
    char resolvedPath[512] = {};
    if (!resolve_image_path(inputPath, uri, resolvedPath,
                            sizeof(resolvedPath))) {
      return;
    }

    const std::uint64_t depAssetId = hash_path_to_asset_id(resolvedPath);
    if (depAssetId == 0ULL) {
      return;
    }

    engine::tools::register_asset_path(graph, depAssetId, resolvedPath);
    if (!engine::tools::add_dependency(graph, meshAssetId, depAssetId)) {
      graphValid = false;
      return;
    }

    if (autoDepDigests != nullptr) {
      bool hashOk = false;
      const std::uint64_t fileHash = hash_file_contents(resolvedPath, &hashOk);
      if (hashOk) {
        autoDepDigests->push_back(DependencyDigest{resolvedPath, fileHash});
      } else if (is_awaited(resolvedPath)) {
        autoDepDigests->push_back(DependencyDigest{
            resolvedPath, engine::content::kAbsentDependencyHash});
      }
    }
  };

  auto processTexture = [&](const cgltf_texture_view &texView) {
    if ((texView.texture == nullptr) || (texView.texture->image == nullptr)) {
      return;
    }
    const cgltf_image *image = texView.texture->image;
    if (image->uri == nullptr) {
      return; // Embedded texture (buffer view), no external dep.
    }
    if (std::strncmp(image->uri, "data:", 5U) == 0) {
      return; // Inline payload: no file to watch.
    }
    if (!seenImages.insert(image).second) {
      return;
    }
    // The URI is percent-encoded; the file on disk is not, so a texture
    // named "my tex.png" must be hashed under its decoded name or an edit
    // to it never triggers a recook.
    char decodedUri[1024] = {};
    const int copied =
        std::snprintf(decodedUri, sizeof(decodedUri), "%s", image->uri);
    if ((copied <= 0) || (copied >= static_cast<int>(sizeof(decodedUri)))) {
      std::fprintf(stderr,
                   "warning: image uri too long to track as a dependency: "
                   "%s\n",
                   image->uri);
      return;
    }
    cgltf_decode_uri(decodedUri);
    addExternalFile(decodedUri);
  };

  // External buffer payloads (.bin) carry the actual vertex data; a
  // payload edit without a.gltf change must still recook.
  for (cgltf_size bi = 0U; bi < data->buffers_count; ++bi) {
    const cgltf_buffer &buffer = data->buffers[bi];
    if ((buffer.uri == nullptr) ||
        (std::strncmp(buffer.uri, "data:", 5U) == 0)) {
      continue; // GLB-embedded or inline base64 payloads have no file.
    }
    addExternalFile(buffer.uri);
  }

  for (cgltf_size mi = 0U; mi < data->meshes_count; ++mi) {
    const cgltf_mesh &mesh = data->meshes[mi];
    for (cgltf_size pi = 0U; pi < mesh.primitives_count; ++pi) {
      const cgltf_primitive &prim = mesh.primitives[pi];
      if (prim.material == nullptr) {
        continue;
      }
      const cgltf_material &mat = *prim.material;

      char matName[512] = {};
      if (mat.name != nullptr) {
        std::snprintf(matName, sizeof(matName), "%s#material:%s", inputPath,
                      mat.name);
      } else {
        std::snprintf(matName, sizeof(matName), "%s#material:%zu", inputPath,
                      static_cast<std::size_t>(mi * 1000U + pi));
      }
      const std::uint64_t matAssetId = hash_path_to_asset_id(matName);
      if (matAssetId != 0ULL) {
        engine::tools::register_asset_path(graph, matAssetId, matName);
        if (!engine::tools::add_dependency(graph, meshAssetId, matAssetId)) {
          graphValid = false;
        }
      }

      // PBR metallic roughness textures.
      if (mat.has_pbr_metallic_roughness) {
        processTexture(mat.pbr_metallic_roughness.base_color_texture);
        processTexture(mat.pbr_metallic_roughness.metallic_roughness_texture);
      }

      // Other textures.
      processTexture(mat.normal_texture);
      processTexture(mat.occlusion_texture);
      processTexture(mat.emissive_texture);
    }
  }
  return graphValid;
}

