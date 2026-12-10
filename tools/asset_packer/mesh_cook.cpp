// Implements glTF mesh cooking: primitive extraction, mesh/metadata file
// writing, collision hull cooking, and dependency collection.

#include "packer_shared.h"

#include <cmath>
#include <cstdint>
#include <cstdio>
#include <cstring>
#include <filesystem>
#include <string>
#include <system_error>
#include <vector>

#include "engine/core/atomic_file.h"
#include "engine/core/json.h"
#include "engine/core/mesh_asset.h"
#include "engine/math/vec3.h"
#include "engine/physics/collider.h"
#include "engine/physics/convex_hull.h"
#include "gltf_bounds.h"
#include "source_contents_record.h"

std::size_t primitive_stride_floats(const PrimitiveData &data) {
  if (data.hasSkin) {
    return 16U;
  }
  return data.hasUVs ? 8U : 6U;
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
                                              cgltf_attribute_type type) {
  if (primitive == nullptr) {
    return nullptr;
  }

  for (cgltf_size i = 0; i < primitive->attributes_count; ++i) {
    const cgltf_attribute &attribute = primitive->attributes[i];
    if ((attribute.type == type) && (attribute.data != nullptr)) {
      return attribute.data;
    }
  }

  return nullptr;
}

bool extract_primitive(const cgltf_primitive *primitive,
                       PrimitiveData *outData,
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

  const cgltf_accessor *positions =
      find_attribute_accessor(primitive, cgltf_attribute_type_position);
  const cgltf_accessor *normals =
      find_attribute_accessor(primitive, cgltf_attribute_type_normal);
  const cgltf_accessor *texcoords =
      find_attribute_accessor(primitive, cgltf_attribute_type_texcoord);
  // A missing NORMAL accessor is acceptable only when the caller will
  // generate normals afterwards; the fields stay zero-initialized until
  // then (generateNormals exists for sources without normals).
  if ((positions == nullptr) ||
      ((normals == nullptr) && !allowMissingNormals)) {
    std::fprintf(stderr,
                 "error: primitive must have POSITION and NORMAL accessors\n");
    return false;
  }

  if ((positions->type != cgltf_type_vec3) ||
      ((normals != nullptr) && (normals->type != cgltf_type_vec3))) {
    std::fprintf(stderr, "error: POSITION and NORMAL must be vec3\n");
    return false;
  }

  if ((normals != nullptr) && (positions->count != normals->count)) {
    std::fprintf(stderr,
                 "error: POSITION and NORMAL vertex counts do not match\n");
    return false;
  }

  const bool hasUVs = (texcoords != nullptr) &&
                      (texcoords->type == cgltf_type_vec2) &&
                      (texcoords->count == positions->count);
  outData->hasUVs = hasUVs;

  const cgltf_accessor *joints =
      find_attribute_accessor(primitive, cgltf_attribute_type_joints);
  const cgltf_accessor *weights =
      find_attribute_accessor(primitive, cgltf_attribute_type_weights);
  const bool hasSkin = (jointRemap != nullptr) && (joints != nullptr) &&
                       (weights != nullptr) &&
                       (joints->type == cgltf_type_vec4) &&
                       (weights->type == cgltf_type_vec4) &&
                       (joints->count == positions->count) &&
                       (weights->count == positions->count);
  outData->hasSkin = hasSkin;
  const std::size_t strideFloats = primitive_stride_floats(*outData);

  if (!accessor_count_is_cookable(positions, strideFloats, "POSITION")) {
    return false;
  }

  const std::size_t vertexCount = static_cast<std::size_t>(positions->count);
  outData->interleavedVertices.assign(vertexCount * strideFloats, 0.0F);

  std::array<float, 3U> position{};
  std::array<float, 3U> normal{};
  std::array<float, 2U> uv{};
  std::array<cgltf_uint, 4U> jointIndices{};
  std::array<float, 4U> jointWeights{};

  for (std::size_t i = 0U; i < vertexCount; ++i) {
    if (!cgltf_accessor_read_float(positions, static_cast<cgltf_size>(i),
                                   position.data(), position.size()) ||
        ((normals != nullptr) &&
         !cgltf_accessor_read_float(normals, static_cast<cgltf_size>(i),
                                    normal.data(), normal.size()))) {
      std::fprintf(stderr, "error: failed to decode vertex attributes\n");
      return false;
    }

    // A non-finite position is not a mesh: it would be cast to int by the
    // thumbnail rasterizer (undefined) and fed to the hull builder.
    if (!std::isfinite(position[0U]) || !std::isfinite(position[1U]) ||
        !std::isfinite(position[2U]) ||
        ((normals != nullptr) &&
         (!std::isfinite(normal[0U]) || !std::isfinite(normal[1U]) ||
          !std::isfinite(normal[2U])))) {
      std::fprintf(stderr,
                   "error: vertex %zu has a non-finite position or normal\n",
                   i);
      return false;
    }

    const std::size_t base = i * strideFloats;
    outData->interleavedVertices[base + 0U] = position[0U];
    outData->interleavedVertices[base + 1U] = position[1U];
    outData->interleavedVertices[base + 2U] = position[2U];
    if (normals != nullptr) {
      outData->interleavedVertices[base + 3U] = normal[0U];
      outData->interleavedVertices[base + 4U] = normal[1U];
      outData->interleavedVertices[base + 5U] = normal[2U];
    }

    if (hasUVs) {
      if (!cgltf_accessor_read_float(texcoords, static_cast<cgltf_size>(i),
                                     uv.data(), uv.size())) {
        std::fprintf(stderr, "error: failed to decode UV attributes\n");
        return false;
      }
      outData->interleavedVertices[base + 6U] = uv[0U];
      outData->interleavedVertices[base + 7U] = uv[1U];
    }

    if (hasSkin) {
      if (!cgltf_accessor_read_uint(joints, static_cast<cgltf_size>(i),
                                    jointIndices.data(),
                                    jointIndices.size()) ||
          !cgltf_accessor_read_float(weights, static_cast<cgltf_size>(i),
                                     jointWeights.data(),
                                     jointWeights.size())) {
        std::fprintf(stderr, "error: failed to decode skin attributes\n");
        return false;
      }
      const float weightSum = jointWeights[0U] + jointWeights[1U] +
                              jointWeights[2U] + jointWeights[3U];
      for (std::size_t c = 0U; c < 4U; ++c) {
        const std::uint32_t joint =
            static_cast<std::uint32_t>(jointIndices[c]);
        if (joint >= jointRemap->size()) {
          std::fprintf(stderr, "error: vertex joint index out of range\n");
          return false;
        }
        outData->interleavedVertices[base + 8U + c] =
            static_cast<float>((*jointRemap)[joint]);
        outData->interleavedVertices[base + 12U + c] =
            (weightSum > 0.0F) ? (jointWeights[c] / weightSum) : 0.0F;
      }
    }
  }

  if (primitive->indices != nullptr) {
    if (!accessor_count_is_cookable(primitive->indices, 1U, "index")) {
      return false;
    }

    const std::size_t indexCount =
        static_cast<std::size_t>(primitive->indices->count);
    outData->indices.assign(indexCount, 0U);

    for (std::size_t i = 0U; i < indexCount; ++i) {
      const cgltf_uint index =
          static_cast<cgltf_uint>(cgltf_accessor_read_index(
              primitive->indices, static_cast<cgltf_size>(i)));
      if (index >= positions->count) {
        std::fprintf(stderr, "error: index out of range\n");
        return false;
      }

      outData->indices[i] = static_cast<std::uint32_t>(index);
    }
  }

  return true;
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

  engine::core::MeshAssetHeader header{};
  header.magic = engine::core::kMeshAssetMagic;
  header.version = data.hasSkin
                       ? engine::core::kMeshAssetVersion3
                       : (data.hasUVs ? engine::core::kMeshAssetVersion2
                                      : engine::core::kMeshAssetVersion);
  header.vertexCount = static_cast<std::uint32_t>(vertexCount);
  header.indexCount = static_cast<std::uint32_t>(data.indices.size());

  // Streamed atomic commit: chunks go straight to the
  // staged temporary, so the resident payload is never double-buffered.
  const std::size_t vertexBytes =
      data.interleavedVertices.size() * sizeof(float);
  const std::size_t indexBytes = data.indices.size() * sizeof(std::uint32_t);
  engine::core::AtomicFileWriter writer{};
  bool ok = writer.begin(outputPath) && writer.write(&header, sizeof(header));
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

/// Relativizes a cook path against the working directory with forward
/// slashes so tracked metadata never embeds a developer machine's absolute
/// paths; paths outside the working tree stay as given.
static std::string portable_metadata_path(const char *path) {
  namespace fs = std::filesystem;
  const fs::path input{path != nullptr ? path : ""};
  std::error_code ec{};
  const fs::path cwd = fs::current_path(ec);
  fs::path result = input.lexically_normal();
  if (!ec) {
    const fs::path relative = fs::proximate(input, cwd, ec);
    if (!ec && !relative.empty() &&
        (relative.begin()->generic_string() != "..")) {
      result = relative.lexically_normal();
    }
  }
  return result.generic_string();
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

  char sourceHashText[17] = {};
  format_hex_u64(sourceHash, sourceHashText);

  engine::core::JsonWriter writer{};
  writer.begin_object();
  writer.write_uint("schemaVersion", 2U);
  writer.write_string("assetId", sourceHashText);
  writer.write_string("typeTag", "mesh");
  const std::string portableSource = portable_metadata_path(inputPath);
  const std::string portableOutput = portable_metadata_path(outputPath);
  writer.write_string("source", portableSource.c_str());
  writer.write_string("output", portableOutput.c_str());
  writer.write_string("assetFormat", "engine.mesh");
  writer.write_uint("assetFormatVersion",
                    data.hasSkin
                        ? engine::core::kMeshAssetVersion3
                        : (data.hasUVs ? engine::core::kMeshAssetVersion2
                                       : engine::core::kMeshAssetVersion));
  writer.write_string("sourceContentHash", sourceHashText);
  writer.write_uint64("fileSize", outputFileSize);
  writer.write_uint64("vertexCount", static_cast<std::uint64_t>(vertexCount));
  writer.write_uint64("indexCount", static_cast<std::uint64_t>(indexCount));
  writer.begin_array("tags");
  writer.end_array();
  writer.begin_array("dependencies");
  for (const DependencyDigest &dependency : dependencies) {
    char dependencyHashText[17] = {};
    format_hex_u64(dependency.hash, dependencyHashText);
    const std::string portableDependency =
        portable_metadata_path(dependency.path.c_str());
    writer.begin_object();
    writer.write_string("path", portableDependency.c_str());
    writer.write_string("hash", dependencyHashText);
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
  // Only when on, as the sidecar writes it, so the .cookmeta of a cook
  // that never set it is unchanged.
  if (importSettings.importAllPrimitives) {
    writer.write_bool("importAllPrimitives", true);
  }
  // The layout write_mesh_file wrote: a skinned mesh is always v3, with
  // texcoords, joints and weights whether the source had UVs or not.
  const char *layout = data.hasSkin  ? "position_normal_texcoord_joints_weights"
                       : data.hasUVs ? "position_normal_texcoord"
                                     : "position_normal";
  writer.write_string("interleavedLayout", layout);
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
    std::fprintf(stderr, "warning: too few vertices (%zu) for convex hull\n",
                 vertexCount);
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
    std::fprintf(stderr, "warning: convex hull build failed\n");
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
        DependencyDigest digest{};
        digest.path = resolvedPath;
        digest.hash = fileHash;
        autoDepDigests->push_back(digest);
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

