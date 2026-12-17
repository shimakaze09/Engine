// Declares the forward programs: the physically-based program and the
// parameters it reads, its INSTANCED sibling, and one program per shading
// model with its skinned sibling, which every forward-shaded draw binds.
// The forward path row owns them (forward_programs.h); the
// forward-over pass and the scene captures draw through them too.

#pragma once

#include "engine/renderer/material.h"
#include "engine/renderer/render_device.h"
#include "engine/renderer/shader_system.h"
#include "engine/renderer/shadow_map.h"
#include "mesh_draw.h"

#include <array>

namespace engine::renderer {

/// The forward programs and the parameters they read. The parameter
/// tokens are global by name on the device, so every program declaring a
/// name shares its token, which is why one parameter set serves the
/// physically-based program, its siblings and the shading-model programs.
struct ForwardPrograms final {
  bool available = false;
  /// The physically-based program: required, since without it no surface
  /// draws forward.
  ShaderProgramHandle shader{};
  DeviceProgramHandle program{};
  /// The INSTANCED vertex variant, loaded only where the program has no
  /// runtime instancing toggle (bgfx); batches bind it instead of setting
  /// uUseInstancing.
  ShaderProgramHandle instancedShader{};
  DeviceProgramHandle instancedProgram{};
  /// The INSTANCE_LIST sibling, which draws a GPU instance set through a
  /// view's culled list (pbr_instance_list.vs.sc) in the views drawn
  /// forward; invalid where the device cannot dispatch the culls, and
  /// with `listParam` the list buffer's binding.
  ShaderProgramHandle listShader{};
  DeviceProgramHandle listProgram{};
  ShaderParam listParam{};
  /// One forward program per registered shading program, indexed by
  /// program id and sized to what a draw key can name, so a key naming an
  /// unregistered program reads an empty entry and the draw falls back to
  /// the physically-based program, said once. The physically-based entry
  /// holds a second reference to `program`. The handles sit beside the
  /// device programs because a reload replaces the device program behind
  /// a handle: the resolve re-reads every registered entry from its
  /// handle, and register_shading_program is the only writer.
  std::array<ShaderProgramHandle, kMaxShadingPrograms> shadingShaders{};
  std::array<DeviceProgramHandle, kMaxShadingPrograms> shadingPrograms{};
  /// Each shading program's skinned sibling, indexed the same way: bound
  /// for a draw whose mesh carries a skin and whose command names a
  /// palette; an empty entry leaves that model's skinned draws in bind
  /// pose, said once.
  std::array<ShaderProgramHandle, kMaxShadingPrograms> skinnedShaders{};
  std::array<DeviceProgramHandle, kMaxShadingPrograms> skinnedPrograms{};
  /// The skinned siblings' palette, u_bones.
  ShaderParam bonesParam{};
  /// The authored surface (its content::AssetId) each program id past the
  /// presets was claimed for, 0 where unclaimed: an id stays its
  /// surface's for the backend's lifetime, loaded or not, so every
  /// material naming the surface draws through one entry
  /// (acquire_authored_shading_program).
  std::array<std::uint64_t, kMaxShadingPrograms> authoredSurfaces{};
  /// Each claimed id's surface cook as its last load found it: the
  /// modification time of the cook's index, which the cook writes after
  /// every binary, so a program that did not load is tried again only
  /// once a cook has finished anew.
  std::array<std::int64_t, kMaxShadingPrograms> authoredStamps{};
  /// Whether the variants load with PBR_FULL, decided once from the
  /// device's samplers, so an authored program matches the presets.
  bool fullVariants = false;
  /// Whether running out of ids for authored surfaces was logged.
  bool authoredIdsExhaustedLogged = false;

  ShaderParam modelLocation{};
  ShaderParam mvpLocation{};
  ShaderParam normalMatrixLocation{};
  ShaderParam albedoLocation{};
  ShaderParam roughnessLocation{};
  ShaderParam metallicLocation{};
  ShaderParam timeLocation{};
  ShaderParam cameraPosLocation{};
  ShaderParam cameraForwardOrthoLocation{};
  ShaderParam iblEnabledLoc{};
  ShaderParam irradianceMapLoc{};
  ShaderParam prefilteredMapLoc{};
  ShaderParam brdfLutLoc{};
  ShaderParam prefilteredMipsLoc{};
  ShaderParam hasAlbedoTextureLocation{};
  ShaderParam albedoMapLocation{};
  ShaderParam opacityLocation{};
  // The texture-backed material slots.
  ShaderParam emissiveLocation{};
  ShaderParam hasMetallicRoughnessTextureLocation{};
  ShaderParam metallicRoughnessMapLocation{};
  ShaderParam hasEmissiveTextureLocation{};
  ShaderParam emissiveMapLocation{};
  ShaderParam hasOcclusionTextureLocation{};
  ShaderParam occlusionMapLocation{};
  ShaderParam hasOpacityTextureLocation{};
  ShaderParam opacityMapLocation{};
  ShaderParam alphaModeLocation{};
  ShaderParam alphaCutoffLocation{};
  ShaderParam uvTilingLocation{};
  ShaderParam uvOffsetLocation{};
  ShaderParam textureUvSetsLocation{};
  ShaderParam viewLocation{};
  ShaderParam viewProjectionLocation{};
  ShaderParam useInstancingLocation{};
  MeshStreamParams meshStreams{};
  ShaderParam foliageWindStrengthLocation{};
  ShaderParam foliageWindFrequencyLocation{};
  ShaderParam foliagePhaseLocation{};
  ShaderParam fogModeLocation{};
  ShaderParam fogStartLocation{};
  ShaderParam fogEndLocation{};
  ShaderParam fogDensityLocation{};
  ShaderParam fogColorLocation{};
  ShaderParam heightFogEnabledLocation{};
  ShaderParam heightFogBaseHeightLocation{};
  ShaderParam heightFogDensityLocation{};
  ShaderParam heightFogFalloffLocation{};
  ShaderParam heightFogStepCountLocation{};
  // Lights (flat array vocabulary: packed
  // vec4 element arrays uploaded through set_param_vec4_array).
  ShaderParam dirLightCountLocation{};
  ShaderParam dirLightDirectionParam{}; // vec4[N]: xyz direction
  ShaderParam dirLightColorParam{};     // vec4[N]: rgb color, w intensity
  ShaderParam pointLightCountLocation{};
  ShaderParam pointLightPosRadiusParam{}; // vec4[N]: xyz pos, w radius
  ShaderParam pointLightColorParam{};     // vec4[N]: rgb color, w intensity
  ShaderParam spotLightCountLocation{};
  ShaderParam spotLightPosRadiusParam{}; // vec4[N]: xyz pos, w radius
  ShaderParam spotLightDirInnerParam{};  // vec4[N]: xyz dir, w innerCone
  ShaderParam spotLightColorParam{};     // vec4[N]: rgb color, w intensity
  ShaderParam spotLightParamsParam{};    // vec4[N]: x outerCone

  // Shadow parameters (matrices as one mat4 array; cascade
  // splits and shadow-light indices packed into single vec4s; the
  // cascade and spot maps are depth atlases behind one sampler
  // each; only the point cubes stay per-slot).
  /// Per draw: 0 when shadow maps leave the draw unshadowed (the draw
  /// command's receiveShadows). Optional; absent, every draw receives.
  ShaderParam receiveShadowsLocation{};
  ShaderParam shadowEnabledLoc{};
  ShaderParam shadowAtlasLoc{};
  ShaderParam shadowMatrixParam{};  // mat4[kShadowCascadeCount]
  ShaderParam cascadeSplitsParam{}; // vec4: split per cascade
  ShaderParam spotShadowEnabledLoc{};
  ShaderParam spotShadowAtlasLoc{};
  ShaderParam spotShadowMatrixParam{};   // mat4[kMaxSpotShadowLights]
  ShaderParam spotShadowLightIdxParam{}; // vec4: light index per slot
  ShaderParam pointShadowEnabledLoc{};
  std::array<ShaderParam, kMaxPointShadowLights> pointShadowMapLocs{};
  ShaderParam pointShadowPosFarParam{};   // vec4[N]: xyz pos, w far
  ShaderParam pointShadowLightIdxParam{}; // vec4: light index per slot

  // The reflection probe lighting the view: its box and centre.
  ShaderParam probeBoxMinLoc{};
  ShaderParam probeBoxMaxLoc{};
  ShaderParam probeCenterLoc{};
};

} // namespace engine::renderer
