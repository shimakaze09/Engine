// Declares the shadows row's state: the depth programs its cascade, spot
// and point maps are drawn with, their skinned and alpha-mask variants,
// and the parameters they read, and which families can draw. The frame
// pass set keeps the programs; the maps stay on the backend, since the
// lighting reads them.

#pragma once

#include "command_buffer_context.h"
#include "command_buffer_flush_internal.h"

#include "engine/renderer/render_device.h"
#include "engine/renderer/shader_system.h"

#include <cstdint>

namespace engine::renderer {

/// The depth program the cascade and spot maps share. REQUIRED: the light
/// MVP, into which the CPU pre-multiplies the model matrix. OPTIONAL: the
/// model matrix, which shadow_depth.vert does not declare today; its
/// upload is guarded on a resolved location.
struct ShadowDepthProgram final {
  ShaderProgramHandle shader{};
  DeviceProgramHandle program{};
  ShaderParam lightMvpLoc{};
  ShaderParam modelLoc{};
};

/// The cube-face depth program of the point maps. REQUIRED: all four, the
/// face MVP, the model matrix the fragment distance needs, and the light
/// position and far plane the depth normalization divides by.
struct PointShadowDepthProgram final {
  ShaderProgramHandle shader{};
  DeviceProgramHandle program{};
  ShaderParam lightMvpLoc{};
  ShaderParam modelLoc{};
  ShaderParam lightPosLoc{};
  ShaderParam farPlaneLoc{};
};

/// An INSTANCE_LIST depth program a GPU instance set casts through, each
/// instance fetched through a view's list. REQUIRED: the light MVP (the
/// light's view-projection alone) and the list; on the point variant the
/// light position and far plane too. Invalid program when it did not load,
/// and the sets' casters then draw as commands.
struct ListedShadowProgram final {
  ShaderProgramHandle shader{};
  DeviceProgramHandle program{};
  ShaderParam lightMvpLoc{};
  ShaderParam listLoc{};
  ShaderParam lightPosLoc{}; // point variant
  ShaderParam farPlaneLoc{}; // point variant
};

/// The SKINNED variant of the depth program. REQUIRED: the light MVP and
/// the bone palette, without which it would draw the bind pose the static
/// program already draws. Its program stays invalid while either is
/// missing, which is what a skinned caster checks.
struct SkinnedShadowDepthProgram final {
  ShaderProgramHandle shader{};
  DeviceProgramHandle program{};
  ShaderParam lightMvpLoc{};
  ShaderParam bonesParam{}; // mat4[kMaxSkinPaletteJoints]
};

/// One alpha-mask shadow program (the MASKED variant of a shadow depth
/// program): the transform uniforms its opaque counterpart takes, plus the
/// opacity mask, cutoff and UV transform it discards against. A field the
/// variant does not declare stays an invalid param.
struct MaskedShadowProgram final {
  ShaderProgramHandle shaderHandle{};
  DeviceProgramHandle program{};
  ShaderParam lightMvpLoc{};
  ShaderParam modelLoc{};    // point variant
  ShaderParam lightPosLoc{}; // point variant
  ShaderParam farPlaneLoc{}; // point variant
  ShaderParam bonesParam{};  // skinned variant, mat4[kMaxSkinPaletteJoints]
  ShaderParam opacityMaskLoc{};
  ShaderParam alphaCutoffLoc{};
  ShaderParam uvTilingLoc{};
  ShaderParam uvOffsetLoc{};
};

/// The shadows row's programs. A family draws while its program resolved
/// and the backend's maps for it were created (shadow_families_ready).
struct ShadowPrograms final {
  ShadowDepthProgram depth{};
  PointShadowDepthProgram point{};
  SkinnedShadowDepthProgram skinned{};
  /// The cascade and spot maps' INSTANCE_LIST depth program, and the point
  /// maps'.
  ListedShadowProgram listed{};
  ListedShadowProgram pointListed{};
  /// Mask-mode casters draw through these, discarding where the mask
  /// falls below its cutoff; every other caster keeps the programs above.
  MaskedShadowProgram masked{};
  MaskedShadowProgram skinnedMasked{};
  MaskedShadowProgram pointMasked{};
  /// Whether `depth` and `point` resolved every required parameter.
  bool depthAvailable = false;
  bool pointAvailable = false;
  /// The palette each skinned program last uploaded: palettes go up as
  /// plain mat4 arrays, per-program uniform state, and their contents are
  /// per frame, so each run of the row starts both empty.
  std::uint32_t lastBonePalette = 0xFFFFFFFFU;
  std::uint32_t lastMaskedBonePalette = 0xFFFFFFFFU;
};

/// Which families can draw: each needs its program resolved and the
/// backend's maps for it created. The cascade and spot maps share the
/// depth program. Cannot fail.
inline ShadowFamilies
shadow_families_ready(const ShadowPrograms &programs,
                      const BackendState &backend) noexcept {
  return ShadowFamilies{
      .directional = programs.depthAvailable && backend.shadowState.initialized,
      .spot = programs.depthAvailable && backend.spotShadowState.initialized,
      .point = programs.pointAvailable && backend.pointShadowState.initialized};
}

} // namespace engine::renderer
