// Declares the shadows row's state: the depth programs its maps are drawn
// with, one per kind of caster for the cascade and spot maps and again for
// the point maps, the parameters they read, and which families can draw. The
// frame pass set keeps the programs; the maps stay on the backend, since the
// lighting reads them.

#pragma once

#include "command_buffer_context.h"
#include "command_buffer_flush_internal.h"

#include "engine/renderer/render_device.h"
#include "engine/renderer/shader_system.h"

#include <cstdint>

namespace engine::renderer {

/// One shadow depth program and the parameters it reads. Those its kind
/// declares are all REQUIRED: the program stays invalid while one is missing,
/// which is what a caster checks before it draws through it. The others stay
/// invalid.
struct ShadowCasterProgram final {
  ShaderProgramHandle shader{};
  DeviceProgramHandle program{};
  ShaderParam viewProjection{}; // the light's, over the world
  ShaderParam model{};          // all but INSTANCE_LIST
  ShaderParam wind{};           // all but INSTANCE_LIST
  ShaderParam instanceList{};   // INSTANCE_LIST
  ShaderParam bones{};          // SKINNED: mat4[kMaxSkinPaletteJoints]
  ShaderParam opacityMask{};    // MASKED, with the three below
  ShaderParam alphaCutoff{};
  ShaderParam uvTiling{};
  ShaderParam uvOffset{};
  ShaderParam lightPosition{}; // point maps, which hold the distance to it
  ShaderParam farPlane{};      // point maps, as a share of this
};

/// The programs one family of maps is drawn with. The plain one draws every
/// caster the others are missing for: a posed mesh in its rest pose, a masked
/// material as a full silhouette.
struct ShadowMapPrograms final {
  ShadowCasterProgram plain{};
  ShadowCasterProgram skinned{};
  /// Mask-mode casters draw through these two, discarding where the mask
  /// falls below its cutoff.
  ShadowCasterProgram masked{};
  ShadowCasterProgram skinnedMasked{};
  /// Draws the GPU instance sets, each instance fetched through a view's
  /// list; without it their instances draw as commands.
  ShadowCasterProgram listed{};
  /// Whether `plain` resolved, without which the family draws nothing.
  bool available = false;
};

/// The shadows row's programs. A family draws while it is available and the
/// backend's maps for it were created (shadow_families_ready).
struct ShadowPrograms final {
  /// The cascade and spot maps', which hold depth along the light's axis.
  ShadowMapPrograms depth{};
  /// The point maps', which hold the distance to the light.
  ShadowMapPrograms point{};
  /// The palette the skinned programs last uploaded. One for all of them:
  /// they read it under one name, which a device holds one value for. Its
  /// contents are per frame, so each run of the row starts it empty.
  std::uint32_t lastBonePalette = 0xFFFFFFFFU;
};

/// Which families can draw: each needs its programs and the backend's maps
/// for it. The cascade and spot maps share theirs. Cannot fail.
inline ShadowFamilies
shadow_families_ready(const ShadowPrograms &programs,
                      const BackendState &backend) noexcept {
  return ShadowFamilies{.directional = programs.depth.available &&
                                       backend.shadowState.initialized,
                        .spot = programs.depth.available &&
                                backend.spotShadowState.initialized,
                        .point = programs.point.available &&
                                 backend.pointShadowState.initialized};
}

} // namespace engine::renderer
