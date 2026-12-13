// Implements the shadow-caster draw shared by the directional, spot and
// point shadow passes, the tests of whether a caster reaches a pass's map,
// and the cache keys of the directional cascades and the local maps over
// what that draw reads.

#include "shadow_caster_draw.h"

#include "command_buffer_context.h"
#include "command_buffer_flush_internal.h"

#include <array>
#include <cstring>

#include "engine/core/hash.h"
#include "engine/core/rng.h"
#include "engine/math/frustum.h"
#include "engine/renderer/command_buffer.h"
#include "engine/renderer/command_buffer_builder.h"
#include "engine/renderer/device_conventions.h"
#include "engine/renderer/material.h"
#include "engine/renderer/mesh_loader.h"
#include "engine/renderer/texture_loader.h"

namespace engine::renderer {

namespace {

/// Texture unit the MASKED shadow stages sample the opacity mask from.
constexpr std::uint32_t kOpacityMaskSlot = 0U;

/// The opacity mask a caster discards against, or invalid when it casts a
/// full silhouette: anything but mask mode, and mask mode with no mask
/// texture, which the lit passes never cut either.
DeviceTextureHandle caster_mask_texture(const Material &material) noexcept {
  if ((material.alphaMode != AlphaMode::Mask) ||
      (material.opacityTexture == kInvalidTextureHandle)) {
    return kInvalidDeviceTexture;
  }
  return texture_device_handle(material.opacityTexture);
}

/// Appends one integer value to an FNV-1a hash.
std::uint64_t hash_u64(std::uint64_t hash, std::uint64_t value) noexcept {
  return core::fnv1a_64_append_u64(hash, value);
}

/// Appends one finite float value to an FNV-1a hash.
std::uint64_t hash_float(std::uint64_t hash, float value) noexcept {
  std::uint32_t bits = 0U;
  if (value != 0.0F) {
    std::memcpy(&bits, &value, sizeof(bits));
  }
  return hash_u64(hash, bits);
}

/// Appends one vector value to an FNV-1a hash.
std::uint64_t hash_vec3(std::uint64_t hash, const math::Vec3 &value) noexcept {
  hash = hash_float(hash, value.x);
  hash = hash_float(hash, value.y);
  return hash_float(hash, value.z);
}

/// Appends one matrix value to an FNV-1a hash.
std::uint64_t hash_mat4(std::uint64_t hash, const math::Mat4 &value) noexcept {
  for (const math::Vec4 &column : value.columns) {
    hash = hash_float(hash, column.x);
    hash = hash_float(hash, column.y);
    hash = hash_float(hash, column.z);
    hash = hash_float(hash, column.w);
  }
  return hash;
}

/// Appends what draw_shadow_caster resolves for one caster this frame: the
/// geometry its mesh handle finds (zero when it finds none, which draws
/// nothing) and the mask it discards against.
std::uint64_t hash_caster_resolution(std::uint64_t hash,
                                     const GpuMeshRegistry *registry,
                                     const DrawCommand &command) noexcept {
  const GpuMesh *mesh = lookup_gpu_mesh(registry, command.mesh);
  hash = hash_u64(hash, (mesh != nullptr) ? mesh->geometry.value : 0U);
  hash = hash_u64(hash, (mesh != nullptr) ? mesh->vertexCount : 0U);
  hash = hash_u64(hash, (mesh != nullptr) ? mesh->indexCount : 0U);
  const DeviceTextureHandle mask = caster_mask_texture(command.material);
  hash = hash_u64(hash, mask.value);
  if (mask != kInvalidDeviceTexture) {
    hash = hash_float(hash, command.material.alphaCutoff);
    hash = hash_float(hash, command.material.uvTiling.x);
    hash = hash_float(hash, command.material.uvTiling.y);
    hash = hash_float(hash, command.material.uvOffset.x);
    hash = hash_float(hash, command.material.uvOffset.y);
  }
  return hash;
}

/// What a shadow map's key hashes of one caster: `sortBits` of its sort
/// key, its identity, sway and transform, and what draw_shadow_caster
/// resolves for it now.
std::uint64_t hash_caster(const GpuMeshRegistry *registry,
                          const DrawCommand &command,
                          std::uint64_t sortBits) noexcept {
  std::uint64_t caster = core::kFnv1a64Offset;
  caster = hash_u64(caster, sortBits);
  caster = hash_u64(caster, command.entity);
  caster = hash_u64(caster, command.mesh.id);
  caster = hash_float(caster, command.foliageWindStrength);
  caster = hash_float(caster, command.foliageWindFrequency);
  caster = hash_float(caster, command.foliageWindPhase);
  caster = hash_u64(caster, command.foliageLodIndex);
  caster = hash_mat4(caster, command.modelMatrix);
  return hash_caster_resolution(caster, registry, command);
}

/// The mesh a caster draws, or null when it resolves to no geometry and
/// draws nothing.
const GpuMesh *drawn_mesh(const GpuMeshRegistry *registry,
                          const DrawCommand &command) noexcept {
  const GpuMesh *mesh = lookup_gpu_mesh(registry, command.mesh);
  return ((mesh != nullptr) && (mesh->geometry != kInvalidDeviceGeometry) &&
          (mesh->vertexCount != 0U))
             ? mesh
             : nullptr;
}

/// Uploads the mask, cutoff and UV transform a bound MASKED program tests.
void upload_mask(const RenderDevice *dev, const MaskedShadowProgram &program,
                 const Material &material, DeviceTextureHandle mask) noexcept {
  dev->set_param_i32(program.opacityMaskLoc,
                     static_cast<std::int32_t>(kOpacityMaskSlot));
  dev->bind_texture_slot(kOpacityMaskSlot, mask);
  dev->set_param_f32(program.alphaCutoffLoc, material.alphaCutoff);
  dev->set_param_vec2(program.uvTilingLoc, &material.uvTiling.x);
  dev->set_param_vec2(program.uvOffsetLoc, &material.uvOffset.x);
}

/// Issues the caster's draw call; returns the triangles drawn.
std::uint32_t issue_draw(const RenderDevice *dev,
                         const GpuMesh &mesh) noexcept {
  if (mesh.indexCount > 0U) {
    dev->draw_indexed(mesh.geometry,
                      static_cast<std::int32_t>(mesh.indexCount));
    return mesh.indexCount / 3U;
  }
  dev->draw(mesh.geometry, PrimitiveTopology::Triangles, 0,
            static_cast<std::int32_t>(mesh.vertexCount));
  return mesh.vertexCount / 3U;
}

/// Point pass: the world matrix and the face view-projection go up apart.
std::uint32_t draw_point_caster(BackendState &backend, const RenderDevice *dev,
                                const GpuMesh &mesh, const DrawCommand &command,
                                const ShadowCasterPass &pass) noexcept {
  const DeviceTextureHandle mask = caster_mask_texture(command.material);
  const MaskedShadowProgram &masked = backend.shadowPointMasked;
  if ((mask != kInvalidDeviceTexture) &&
      (masked.program != kInvalidDeviceProgram)) {
    dev->bind_program(masked.program);
    dev->set_param_mat4(masked.lightMvpLoc, &pass.viewProjection.columns[0].x);
    dev->set_param_mat4(masked.modelLoc, &command.modelMatrix.columns[0].x);
    dev->set_param_vec3(masked.lightPosLoc, &pass.lightPosition.x);
    dev->set_param_f32(masked.farPlaneLoc, pass.farPlane);
    upload_mask(dev, masked, command.material, mask);
    const std::uint32_t triangles = issue_draw(dev, mesh);
    dev->bind_program(pass.baseProgram);
    return triangles;
  }
  if (backend.shadowPointLightMvpLoc.valid()) {
    dev->set_param_mat4(backend.shadowPointLightMvpLoc,
                        &pass.viewProjection.columns[0].x);
  }
  if (backend.shadowPointModelLoc.valid()) {
    dev->set_param_mat4(backend.shadowPointModelLoc,
                        &command.modelMatrix.columns[0].x);
  }
  return issue_draw(dev, mesh);
}

} // namespace

std::uint32_t draw_shadow_caster(BackendState &backend, const RenderDevice *dev,
                                 const GpuMesh &mesh,
                                 const DrawCommand &command,
                                 const ShadowCasterPass &pass) noexcept {
  if (pass.point) {
    return draw_point_caster(backend, dev, mesh, command, pass);
  }

  const math::Mat4 lightMvp =
      math::mul(pass.viewProjection, command.modelMatrix);
  const DeviceTextureHandle mask = caster_mask_texture(command.material);
  const bool masked = mask != kInvalidDeviceTexture;
  const bool posed =
      mesh.hasSkin && (command.skinPalette != kInvalidSkinPalette);

  // Param tokens resolve against the bound program on both backends, so
  // each program is bound before its palette and uniforms upload (a stale
  // bind once sent the palette into the static program's uniforms). A
  // palette that cannot upload drops to the next program that fits. The
  // pass's base program is bound on entry and on every return.
  bool baseBound = true;
  if (posed && masked &&
      (backend.shadowSkinnedMasked.program != kInvalidDeviceProgram)) {
    const MaskedShadowProgram &program = backend.shadowSkinnedMasked;
    dev->bind_program(program.program);
    baseBound = false;
    if (upload_bone_palette(dev, command.skinPalette, program.bonesParam,
                            &backend.lastShadowMaskedBonePalette)) {
      dev->set_param_mat4(program.lightMvpLoc, &lightMvp.columns[0].x);
      upload_mask(dev, program, command.material, mask);
      const std::uint32_t triangles = issue_draw(dev, mesh);
      dev->bind_program(pass.baseProgram);
      return triangles;
    }
  }
  if (posed && (backend.shadowDepthSkinnedProgram != kInvalidDeviceProgram)) {
    dev->bind_program(backend.shadowDepthSkinnedProgram);
    baseBound = false;
    if (upload_bone_palette(dev, command.skinPalette,
                            backend.shadowSkinnedBonesParam,
                            &backend.lastShadowBonePalette)) {
      if (backend.shadowSkinnedLightMvpLoc.valid()) {
        dev->set_param_mat4(backend.shadowSkinnedLightMvpLoc,
                            &lightMvp.columns[0].x);
      }
      const std::uint32_t triangles = issue_draw(dev, mesh);
      dev->bind_program(pass.baseProgram);
      return triangles;
    }
  }
  if (masked && (backend.shadowMasked.program != kInvalidDeviceProgram)) {
    const MaskedShadowProgram &program = backend.shadowMasked;
    dev->bind_program(program.program);
    dev->set_param_mat4(program.lightMvpLoc, &lightMvp.columns[0].x);
    upload_mask(dev, program, command.material, mask);
    const std::uint32_t triangles = issue_draw(dev, mesh);
    dev->bind_program(pass.baseProgram);
    return triangles;
  }

  if (!baseBound) {
    dev->bind_program(pass.baseProgram);
  }
  if (backend.shadowLightMvpLoc.valid()) {
    dev->set_param_mat4(backend.shadowLightMvpLoc, &lightMvp.columns[0].x);
  }
  if (backend.shadowModelLoc.valid()) {
    dev->set_param_mat4(backend.shadowModelLoc,
                        &command.modelMatrix.columns[0].x);
  }
  return issue_draw(dev, mesh);
}

bool shadow_caster_reaches(const math::Frustum &frustum, const GpuMesh &mesh,
                           const DrawCommand &command) noexcept {
  math::Vec3 center{};
  math::Vec3 half{};
  draw_world_bounds(command.modelMatrix, mesh.boundsCenter,
                    mesh.boundsHalfExtents, command.foliageWindStrength,
                    &center, &half);
  return !math::frustum_excludes_box(frustum, center, half);
}

math::Frustum shadow_caster_frustum(const math::Mat4 &viewProjection) noexcept {
  math::Frustum frustum = math::frustum_from_view_projection(
      viewProjection, device_depth_zero_one());
  // A plane no box falls behind.
  const math::Plane inert{math::Vec3(0.0F, 0.0F, 0.0F), 1.0F};
  for (const math::Plane &plane : frustum.planes) {
    const math::Vec3 &n = plane.normal;
    // A singular matrix (a light with no direction) bounds nothing, and
    // culling by it would drop casters at random: the pass draws them all.
    if (!(((n.x * n.x) + (n.y * n.y) + (n.z * n.z)) > 0.5F)) {
      for (math::Plane &each : frustum.planes) {
        each = inert;
      }
      return frustum;
    }
  }
  return frustum;
}

math::Frustum cascade_caster_frustum(const math::Mat4 &lightVP) noexcept {
  math::Frustum frustum = shadow_caster_frustum(lightVP);
  // The near plane (index 4) is made one no box falls behind.
  frustum.planes[4] = math::Plane{math::Vec3(0.0F, 0.0F, 0.0F), 1.0F};
  return frustum;
}

CascadeCacheKeys directional_cascade_cache_keys(
    const FrameFlushContext &ctx,
    const std::array<math::Mat4, kShadowCascadeCount> &matrices) noexcept {
  const DirectionalLightData &light = ctx.lights.directionalLights[0];
  std::uint64_t base = core::kFnv1a64Offset;
  base = hash_vec3(base, light.direction);
  base = hash_vec3(base, light.color);
  base = hash_float(base, light.intensity);
  CascadeCacheKeys out{};
  std::array<math::Frustum, kShadowCascadeCount> frusta{};
  for (std::size_t c = 0U; c < kShadowCascadeCount; ++c) {
    out.keys[c] = hash_mat4(base, matrices[c]);
    frusta[c] = cascade_caster_frustum(matrices[c]);
  }
  for_each_shadow_caster(ctx, [&](const DrawCommand &command) noexcept {
    const std::uint64_t caster =
        hash_caster(ctx.registry, command, command.sortKey.value);
    const GpuMesh *mesh = drawn_mesh(ctx.registry, command);
    const bool drawn = mesh != nullptr;
    for (std::size_t c = 0U; c < kShadowCascadeCount; ++c) {
      // A caster that draws nothing yet still keys every cascade, so the
      // frame its geometry arrives redraws the maps it reaches.
      if (drawn && !shadow_caster_reaches(frusta[c], *mesh, command)) {
        continue;
      }
      out.keys[c] = hash_u64(out.keys[c], caster);
      out.animated[c] = out.animated[c] ||
                        (drawn && (command.skinPalette != kInvalidSkinPalette));
    }
  });
  return out;
}

bool local_caster_reaches(const LocalShadowVolume &volume, const GpuMesh &mesh,
                          const DrawCommand &command) noexcept {
  math::Vec3 center{};
  math::Vec3 half{};
  draw_world_bounds(command.modelMatrix, mesh.boundsCenter,
                    mesh.boundsHalfExtents, command.foliageWindStrength,
                    &center, &half);
  return math::sphere_intersects_box(volume.range, center, half) &&
         !math::frustum_excludes_box(volume.frustum, center, half);
}

LocalShadowCacheKey
local_shadow_cache_key(const FrameFlushContext &ctx,
                       const ShadowCasterPass &pass,
                       const LocalShadowVolume &volume) noexcept {
  std::uint64_t base = core::kFnv1a64Offset;
  base = hash_mat4(base, pass.viewProjection);
  base = hash_u64(base, pass.point ? 1U : 0U);
  base = hash_vec3(base, pass.lightPosition);
  base = hash_float(base, pass.farPlane);
  base = hash_u64(base, pass.baseProgram.value);
  std::uint64_t sum = 0U;
  std::uint64_t count = 0U;
  LocalShadowCacheKey out{};
  for_each_shadow_caster(ctx, [&](const DrawCommand &command) noexcept {
    const GpuMesh *mesh = drawn_mesh(ctx.registry, command);
    // A caster that draws nothing yet keys the map, so the frame its
    // geometry arrives redraws it.
    if ((mesh != nullptr) && !local_caster_reaches(volume, *mesh, command)) {
      return;
    }
    // Mixed before summing, so the sum does not cancel structure in the
    // FNV hashes; a sum ignores the order the view listed the casters in.
    std::uint64_t mixer = hash_caster(ctx.registry, command,
                                      draw_key_state_bits(command.sortKey));
    sum += core::splitmix64_next(&mixer);
    ++count;
    out.animated =
        out.animated ||
        ((mesh != nullptr) && (command.skinPalette != kInvalidSkinPalette));
  });
  out.key = hash_u64(hash_u64(base, sum), count);
  return out;
}

} // namespace engine::renderer
