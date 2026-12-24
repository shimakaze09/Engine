// Declares the C++ side of shadow_lookup.sh, the lookups in the shadow maps
// that the deferred and the forward lighting programs share: the parameters
// they read, and the upload that fills them from the maps the shadow passes
// drew.

#pragma once

#include "engine/math/mat4.h"
#include "engine/renderer/render_device.h"
#include "engine/renderer/shadow_map.h"

#include <array>

namespace engine::renderer {

struct BackendState;
struct SceneLightData;

/// Which shadow families a pass draws with: the directional cascades, the
/// spot maps and the point cubes.
struct ShadowFamilies final {
  bool directional = false;
  bool spot = false;
  bool point = false;
};

/// Where one lighting program takes its shadows from. All OPTIONAL: a program
/// built without shadows declares none of them.
struct ShadowLookupParams final {
  ShaderParam enabled{};
  ShaderParam atlas{};
  ShaderParam matrices{};      // mat4[kShadowCascadeCount]
  ShaderParam cascadeSplits{}; // vec4: split distance per cascade
  ShaderParam texelWidths{};   // vec4: shadow_texel_width per cascade
  ShaderParam spotEnabled{};
  ShaderParam spotAtlas{};
  ShaderParam spotMatrices{};     // mat4[kMaxSpotShadowLights]
  ShaderParam spotLightIndices{}; // vec4: light index per slot
  ShaderParam spotTexelWidths{};  // vec4: shadow_texel_width per slot
  ShaderParam pointEnabled{};
  std::array<ShaderParam, kMaxPointShadowLights> pointMaps{};
  ShaderParam pointPlaces{};       // vec4[N]: xyz position, w far plane
  ShaderParam pointLightIndices{}; // vec4: light index per slot
};

/// The light each slot's map belongs to, counted as the program counts its
/// lights; -1 for a slot whose light it does not shade.
struct ShadowLightIndices final {
  std::array<float, kMaxSpotShadowLights> spot{-1.0F, -1.0F, -1.0F, -1.0F};
  std::array<float, kMaxPointShadowLights> point{-1.0F, -1.0F, -1.0F, -1.0F};
};

/// How many metres of the scene one texel of a shadow map covers across the
/// light, for a map of `resolution` texels a side drawn with
/// `lightViewProjection`: everywhere under the sun's parallel light, and at
/// a metre along the axis under a spot light's, where it grows with that
/// distance. 0 for a matrix of zeros.
float shadow_texel_width(const math::Mat4 &lightViewProjection,
                         int resolution) noexcept;

/// Reads the shadow parameters of `program`. `dev` must not be null.
void resolve_shadow_lookup(ShadowLookupParams &params, const RenderDevice *dev,
                           DeviceProgramHandle program) noexcept;

/// Gives the bound program the maps the shadow passes last drew: their
/// textures, light matrices and light positions, and which of `families` it
/// is to look up. The light indices go up apart, through
/// upload_shadow_light_indices. Render thread, inside the pass that draws
/// with the program.
void upload_shadow_lookup(const ShadowLookupParams &params,
                          const BackendState &backend, const RenderDevice *dev,
                          const SceneLightData &lights,
                          ShadowFamilies families) noexcept;

/// Tells the bound program which of its lights each shadow slot belongs to.
void upload_shadow_light_indices(const ShadowLookupParams &params,
                                 const RenderDevice *dev,
                                 const ShadowLightIndices &indices) noexcept;

/// Lets go of the maps' texture units after a pass that looked them up.
void unbind_shadow_maps(const RenderDevice *dev) noexcept;

} // namespace engine::renderer
