// Implements the shadow-caster draw shared by the directional, spot and
// point shadow passes, the tests of whether a caster reaches a pass's map,
// and the cache keys of the directional cascades and the local maps over
// what that draw reads.

#include "shadow_caster_draw.h"

#include "alpha_mask.h"
#include "command_buffer_context.h"
#include "command_buffer_flush_internal.h"
#include "mesh_draw.h"
#include "shadow_programs_state.h"

#include <array>
#include <cstring>
#include <initializer_list>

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
  hash = hash_u64(hash, command.section);
  const DeviceTextureHandle mask = alpha_mask_texture(command.material);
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

/// The wind that bends a caster at `timeSeconds`, as the lit passes bend what
/// they draw: its strength, its frequency, and the time with the caster's
/// phase added. All zero for a caster no wind reaches, which looks the same at
/// any time.
math::Vec3 caster_wind(const DrawCommand &command, float timeSeconds) noexcept {
  return (command.foliageWindStrength > 0.0F)
             ? math::Vec3(command.foliageWindStrength,
                          command.foliageWindFrequency,
                          timeSeconds + command.foliageWindPhase)
             : math::Vec3();
}

/// What a shadow map's key hashes of one caster: `sortBits` of its sort
/// key, its identity, transform and wind, and what draw_shadow_caster
/// resolves for it now.
std::uint64_t hash_caster(const FrameFlushContext &ctx,
                          const DrawCommand &command,
                          std::uint64_t sortBits) noexcept {
  std::uint64_t caster = core::kFnv1a64Offset;
  caster = hash_u64(caster, sortBits);
  caster = hash_u64(caster, command.entity);
  caster = hash_u64(caster, command.mesh.id);
  caster = hash_vec3(caster, caster_wind(command, ctx.timeSeconds));
  caster = hash_u64(caster, command.foliageLodIndex);
  caster = hash_mat4(caster, command.modelMatrix);
  return hash_caster_resolution(caster, ctx.registry, command);
}

/// Appends the programs a family's maps are drawn through, which a shader
/// reload replaces.
std::uint64_t hash_programs(std::uint64_t hash,
                            const ShadowMapPrograms &family) noexcept {
  for (const ShadowCasterProgram *program :
       {&family.plain, &family.skinned, &family.masked, &family.skinnedMasked,
        &family.listed}) {
    hash = hash_u64(hash, program->program.value);
  }
  return hash;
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
void upload_mask(const RenderDevice *dev, const ShadowCasterProgram &program,
                 const Material &material, DeviceTextureHandle mask) noexcept {
  dev->set_param_i32(program.opacityMask,
                     static_cast<std::int32_t>(kOpacityMaskSlot));
  dev->bind_texture_slot(kOpacityMaskSlot, mask);
  dev->set_param_f32(program.alphaCutoff, material.alphaCutoff);
  dev->set_param_vec2(program.uvTiling, &material.uvTiling.x);
  dev->set_param_vec2(program.uvOffset, &material.uvOffset.x);
}

/// The program of `family` that fits a caster best, its plain one when no
/// other does. For a `posed` caster that a skinned one fits, the caster's
/// palette is on the device then, and `*lastPalette` names it.
const ShadowCasterProgram &
fitting_program(const RenderDevice *dev, const ShadowMapPrograms &family,
                std::uint32_t palette, bool posed, bool masked,
                std::uint32_t *lastPalette) noexcept {
  struct Choice final {
    const ShadowCasterProgram *program;
    bool posed;
    bool masked;
  };
  const std::array<Choice, 3> choices = {{{&family.skinnedMasked, true, true},
                                          {&family.skinned, true, false},
                                          {&family.masked, false, true}}};
  for (const Choice &choice : choices) {
    const bool fits = (posed || !choice.posed) && (masked || !choice.masked) &&
                      (choice.program->program != kInvalidDeviceProgram);
    // A palette that cannot upload leaves the caster to the next that fits.
    if (fits && (!choice.posed ||
                 upload_bone_palette(dev, palette, choice.program->bones,
                                     lastPalette))) {
      return *choice.program;
    }
  }
  return family.plain;
}

} // namespace

void begin_shadow_casters(const RenderDevice *dev,
                          const ShadowMapPrograms &family,
                          const ShadowCasterPass &pass) noexcept {
  const ShadowCasterProgram &plain = family.plain;
  dev->bind_program(plain.program);
  dev->set_param_mat4(plain.viewProjection, &pass.viewProjection.columns[0].x);
  if (pass.point) {
    dev->set_param_vec3(plain.lightPosition, &pass.lightPosition.x);
    dev->set_param_f32(plain.farPlane, pass.farPlane);
  }
}

std::uint32_t draw_shadow_caster(ShadowPrograms &programs,
                                 const RenderDevice *dev, const GpuMesh &mesh,
                                 const DrawCommand &command,
                                 const ShadowCasterPass &pass) noexcept {
  const DeviceTextureHandle mask = alpha_mask_texture(command.material);
  const bool posed =
      mesh.hasSkin && (command.skinPalette != kInvalidSkinPalette);
  const ShadowMapPrograms &family =
      pass.point ? programs.point : programs.depth;
  const ShadowCasterProgram &program =
      fitting_program(dev, family, command.skinPalette, posed,
                      mask != kInvalidDeviceTexture, &programs.lastBonePalette);
  const bool plain = &program == &family.plain;
  if (!plain) {
    dev->bind_program(program.program);
  }
  const math::Vec3 wind = caster_wind(command, pass.timeSeconds);
  dev->set_param_mat4(program.model, &command.modelMatrix.columns[0].x);
  dev->set_param_vec3(program.wind, &wind.x);
  if (program.opacityMask.valid()) {
    upload_mask(dev, program, command.material, mask);
  }
  const std::uint32_t triangles = draw_mesh_section(dev, mesh, command.section);
  if (!plain) {
    dev->bind_program(family.plain.program);
  }
  return triangles;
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
    const FrameFlushContext &ctx, const ShadowMapPrograms &family,
    const std::array<math::Mat4, kShadowCascadeCount> &matrices,
    const InstanceSetList *castingSets) noexcept {
  const DirectionalLightData &light = ctx.lights.directionalLights[0];
  std::uint64_t base = hash_programs(core::kFnv1a64Offset, family);
  base = hash_vec3(base, light.direction);
  base = hash_vec3(base, light.color);
  base = hash_float(base, light.intensity);
  CascadeCacheKeys out{};
  std::array<math::Frustum, kShadowCascadeCount> frusta{};
  for (std::size_t c = 0U; c < kShadowCascadeCount; ++c) {
    out.keys[c] = hash_mat4(base, matrices[c]);
    frusta[c] = cascade_caster_frustum(matrices[c]);
  }
  for (std::size_t s = 0U; (castingSets != nullptr) && (s < castingSets->count);
       ++s) {
    for (std::uint64_t &key : out.keys) {
      key = hash_u64(hash_u64(key, castingSets->sets[s].key),
                     castingSets->sets[s].contentHash);
    }
  }
  for_each_shadow_caster(ctx, [&](const DrawCommand &command) noexcept {
    if (!caster_in_light_mask(command, light.layers) ||
        ((castingSets != nullptr) &&
         ((command.passMask & kPassSetInstance) != 0U))) {
      return;
    }
    const std::uint64_t caster =
        hash_caster(ctx, command, command.sortKey.value);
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
  return caster_in_light_mask(command, volume.layers) &&
         math::sphere_intersects_box(volume.range, center, half) &&
         !math::frustum_excludes_box(volume.frustum, center, half);
}

LocalShadowCacheKey local_shadow_cache_key(
    const FrameFlushContext &ctx, const ShadowMapPrograms &family,
    const ShadowCasterPass &pass, const LocalShadowVolume &volume,
    const InstanceSetList *castingSets) noexcept {
  std::uint64_t base = hash_programs(core::kFnv1a64Offset, family);
  base = hash_mat4(base, pass.viewProjection);
  base = hash_u64(base, pass.point ? 1U : 0U);
  base = hash_vec3(base, pass.lightPosition);
  base = hash_float(base, pass.farPlane);
  for (std::size_t s = 0U; (castingSets != nullptr) && (s < castingSets->count);
       ++s) {
    const InstanceSetDraw &set = castingSets->sets[s];
    if (set.castShadows && ((set.layers & volume.layers) != 0U)) {
      base = hash_u64(hash_u64(base, set.key), set.contentHash);
    }
  }
  std::uint64_t sum = 0U;
  std::uint64_t count = 0U;
  LocalShadowCacheKey out{};
  for_each_shadow_caster(ctx, [&](const DrawCommand &command) noexcept {
    if ((castingSets != nullptr) &&
        ((command.passMask & kPassSetInstance) != 0U)) {
      return;
    }
    const GpuMesh *mesh = drawn_mesh(ctx.registry, command);
    // A caster that draws nothing yet keys the map, so the frame its
    // geometry arrives redraws it.
    if (!caster_in_light_mask(command, volume.layers) ||
        ((mesh != nullptr) && !local_caster_reaches(volume, *mesh, command))) {
      return;
    }
    // Mixed before summing, so the sum does not cancel structure in the
    // FNV hashes; a sum ignores the order the view listed the casters in.
    std::uint64_t mixer =
        hash_caster(ctx, command, draw_key_state_bits(command.sortKey));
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
