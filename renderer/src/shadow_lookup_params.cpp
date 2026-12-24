// Implements the C++ side of shadow_lookup.sh: finding its parameters in a
// program, and filling them from the backend's shadow maps.

#include "shadow_lookup_params.h"

#include "command_buffer_context.h"
#include "command_buffer_math.h"
#include "texture_units.h"

#include "engine/math/mat4.h"
#include "engine/math/vec3.h"
#include "engine/math/vec4.h"
#include "engine/renderer/scene_lights.h"

#include <array>
#include <cstddef>
#include <cstdint>

namespace engine::renderer {

namespace {

/// The samplers of the point lights' maps, slot by slot.
constexpr std::array kPointMapNames = {"uPointShadowMap0", "uPointShadowMap1",
                                       "uPointShadowMap2", "uPointShadowMap3"};
static_assert(kPointMapNames.size() == kMaxPointShadowLights);

/// Binds `texture` to `unit` and points `sampler` there. Both are due even
/// where a family is off: Vulkan-family devices need every sampler a program
/// declares to hold a texture at a draw, and a cube sampler left at unit 0
/// aliases the 2-D sampler there, which GL refuses to draw with.
void bind_shadow_map(const RenderDevice *dev, ShaderParam sampler, int unit,
                     DeviceTextureHandle texture) noexcept {
  if (dev->bind_texture_slot != nullptr) {
    dev->bind_texture_slot(static_cast<std::uint32_t>(unit), texture);
  }
  if (sampler.valid()) {
    dev->set_param_i32(sampler, unit);
  }
}

void set_switch(const RenderDevice *dev, ShaderParam param, bool on) noexcept {
  if (param.valid()) {
    dev->set_param_i32(param, on ? 1 : 0);
  }
}

template <std::size_t kCount>
void set_matrices(const RenderDevice *dev, ShaderParam param,
                  const std::array<math::Mat4, kCount> &matrices) noexcept {
  if ((dev->set_param_mat4_array != nullptr) && param.valid()) {
    dev->set_param_mat4_array(param, &matrices[0].columns[0].x,
                              static_cast<std::int32_t>(kCount));
  }
}

void upload_cascades(const ShadowLookupParams &params,
                     const BackendState &backend, const RenderDevice *dev,
                     bool on) noexcept {
  bind_shadow_map(dev, params.atlas, kShadowCascadeAtlasUnit,
                  on ? backend.cascade_atlas() : backend.fallbackTexture2D);
  std::array<math::Mat4, kShadowCascadeCount> matrices{};
  std::array<float, kShadowCascadeCount> splits{};
  std::array<float, kShadowCascadeCount> widths{};
  for (std::size_t c = 0U; c < kShadowCascadeCount; ++c) {
    const CascadeData &cascade = backend.shadowState.cascades[c];
    matrices[c] = cascade.lightViewProjection;
    splits[c] = cascade.splitDistance;
    widths[c] =
        shadow_texel_width(cascade.lightViewProjection, kShadowMapResolution);
  }
  set_matrices(dev, params.matrices, matrices);
  if (params.cascadeSplits.valid()) {
    dev->set_param_vec4(params.cascadeSplits, splits.data());
  }
  if (params.texelWidths.valid()) {
    dev->set_param_vec4(params.texelWidths, widths.data());
  }
  set_switch(dev, params.enabled, on);
}

void upload_spots(const ShadowLookupParams &params, const BackendState &backend,
                  const RenderDevice *dev, bool on) noexcept {
  bind_shadow_map(dev, params.spotAtlas, kSpotShadowAtlasUnit,
                  on ? backend.spotShadowState.depthAtlasTexture
                     : backend.fallbackTexture2D);
  std::array<math::Mat4, kMaxSpotShadowLights> matrices{};
  std::array<float, kMaxSpotShadowLights> widths{};
  for (std::size_t s = 0U; s < kMaxSpotShadowLights; ++s) {
    matrices[s] = backend.spotShadowState.slots[s].lightViewProjection;
    widths[s] = shadow_texel_width(matrices[s], kSpotShadowMapResolution);
  }
  set_matrices(dev, params.spotMatrices, matrices);
  if (params.spotTexelWidths.valid()) {
    dev->set_param_vec4(params.spotTexelWidths, widths.data());
  }
  set_switch(dev, params.spotEnabled, on);
}

void upload_points(const ShadowLookupParams &params,
                   const BackendState &backend, const RenderDevice *dev,
                   const SceneLightData &lights, bool on) noexcept {
  std::array<math::Vec4, kMaxPointShadowLights> places{};
  for (std::size_t s = 0U; s < kMaxPointShadowLights; ++s) {
    const PointShadowData &slot = backend.pointShadowState.slots[s];
    bind_shadow_map(dev, params.pointMaps[s],
                    kPointShadowUnitBase + static_cast<int>(s),
                    on ? slot.depthCubemap : backend.fallbackCubemap);
    const math::Vec3 place =
        point_shadow_slot_light_position(slot.lightIndex, lights);
    places[s] = math::Vec4(place.x, place.y, place.z, slot.farPlane);
  }
  if ((dev->set_param_vec4_array != nullptr) && params.pointPlaces.valid()) {
    dev->set_param_vec4_array(params.pointPlaces, &places[0].x,
                              static_cast<std::int32_t>(places.size()));
  }
  set_switch(dev, params.pointEnabled, on);
}

} // namespace

float shadow_texel_width(const math::Mat4 &lightViewProjection,
                         int resolution) noexcept {
  // The matrix's first row says how far across the map a place lies, from -1
  // at one edge to 1 at the other, so its length is what a metre comes to.
  const float metre = math::length(math::Vec3(lightViewProjection.columns[0].x,
                                              lightViewProjection.columns[1].x,
                                              lightViewProjection.columns[2].x));
  return (metre > 0.0F) ? (2.0F / (metre * static_cast<float>(resolution)))
                        : 0.0F;
}

void resolve_shadow_lookup(ShadowLookupParams &params, const RenderDevice *dev,
                           DeviceProgramHandle program) noexcept {
  params.enabled = dev->shader_param(program, "uShadowEnabled");
  params.atlas = dev->shader_param(program, "uShadowAtlas");
  params.matrices = dev->shader_param(program, "uShadowMatrix");
  params.cascadeSplits = dev->shader_param(program, "uCascadeSplits");
  params.texelWidths = dev->shader_param(program, "uShadowTexel");
  params.spotEnabled = dev->shader_param(program, "uSpotShadowEnabled");
  params.spotAtlas = dev->shader_param(program, "uSpotShadowAtlas");
  params.spotMatrices = dev->shader_param(program, "uSpotShadowMatrix");
  params.spotLightIndices =
      dev->shader_param(program, "uSpotShadowLightIdxVec");
  params.spotTexelWidths = dev->shader_param(program, "uSpotShadowTexel");
  params.pointEnabled = dev->shader_param(program, "uPointShadowEnabled");
  for (std::size_t i = 0U; i < kPointMapNames.size(); ++i) {
    params.pointMaps[i] = dev->shader_param(program, kPointMapNames[i]);
  }
  params.pointPlaces = dev->shader_param(program, "uPointShadowPosFar");
  params.pointLightIndices =
      dev->shader_param(program, "uPointShadowLightIdxVec");
}

void upload_shadow_lookup(const ShadowLookupParams &params,
                          const BackendState &backend, const RenderDevice *dev,
                          const SceneLightData &lights,
                          ShadowFamilies families) noexcept {
  upload_cascades(params, backend, dev, families.directional);
  upload_spots(params, backend, dev, families.spot);
  upload_points(params, backend, dev, lights, families.point);
}

void upload_shadow_light_indices(const ShadowLookupParams &params,
                                 const RenderDevice *dev,
                                 const ShadowLightIndices &indices) noexcept {
  if (params.spotLightIndices.valid()) {
    dev->set_param_vec4(params.spotLightIndices, indices.spot.data());
  }
  if (params.pointLightIndices.valid()) {
    dev->set_param_vec4(params.pointLightIndices, indices.point.data());
  }
}

void unbind_shadow_maps(const RenderDevice *dev) noexcept {
  dev->bind_texture_slot(static_cast<std::uint32_t>(kShadowCascadeAtlasUnit),
                         kInvalidDeviceTexture);
  dev->bind_texture_slot(static_cast<std::uint32_t>(kSpotShadowAtlasUnit),
                         kInvalidDeviceTexture);
  for (std::size_t s = 0U; s < kMaxPointShadowLights; ++s) {
    dev->bind_texture_slot(static_cast<std::uint32_t>(kPointShadowUnitBase) +
                               static_cast<std::uint32_t>(s),
                           kInvalidDeviceTexture);
  }
}

} // namespace engine::renderer
