// Declares the G-buffer pass's state: its static, instanced and skinned
// programs and the parameters they read, kept by the frame pass set. The
// pass itself is gbuffer_pass.h.

#pragma once

#include "command_buffer_flush_internal.h"
#include "mesh_draw.h"

#include "engine/renderer/render_device.h"
#include "engine/renderer/shader_system.h"

#include <cstdint>

namespace engine::renderer {

/// One G-buffer program and its parameters. The static and the skinned
/// program both build gbuffer.frag, so they read the same names; the
/// skinned one also reads its bone palette. REQUIRED: the model, view,
/// projection and normal matrices, the albedo, the render layers and the
/// surface flags (left unset, every surface would read as on no layer,
/// which no light reaches, and as receiving no shadow), and the palette
/// for the skinned program. The rest are optional:
/// the instancing toggle (bgfx's ports omit it, and instanced submission is
/// gated on it), time and the foliage wind, the albedo texture
/// (uHasAlbedoTexture 0 falls back to the flat colour), the scalar material
/// channels, the texture-backed material slots and the mesh's optional streams.
struct GBufferProgram final {
  ShaderProgramHandle shader{};
  DeviceProgramHandle program{};
  ShaderParam model{};
  ShaderParam view{};
  ShaderParam projection{};
  ShaderParam normalMatrix{};
  ShaderParam useInstancing{};
  ShaderParam time{};
  ShaderParam foliageWindStrength{};
  ShaderParam foliageWindFrequency{};
  ShaderParam foliagePhase{};
  ShaderParam albedo{};
  /// The draw's render layers, low and high 16 bits in x and y.
  ShaderParam renderLayers{};
  /// The draw's surface flags in x (gbuffer_normal.sh's GBUFFER_FLAG_*):
  /// 1 when shadow maps darken it.
  ShaderParam surfaceFlags{};
  ShaderParam hasAlbedoTexture{};
  ShaderParam albedoTexture{};
  ShaderParam metallic{};
  ShaderParam roughness{};
  ShaderParam ambientOcclusion{};
  ShaderParam emissive{};
  MaterialTextureUniformLocs material{};
  MeshStreamParams streams{};
  ShaderParam bones{};
};

/// The pass's programs, shared by every view. The static program is the
/// pass: without it the pass is unavailable and the view draws forward.
/// The INSTANCED sibling is loaded only where the static program has no
/// instancing toggle; without it batches draw a command at a time. The
/// INSTANCE_LIST sibling, loaded where the device has compute, draws GPU
/// instance sets through their views' lists (`listParam` its
/// u_instanceList); without it they are not drawn. The skinned program
/// needs mat4-array uploads; without it skinned meshes draw in bind pose.
struct GBufferPassResources final {
  bool available = false;
  GBufferProgram base{};
  ShaderProgramHandle instancedShader{};
  DeviceProgramHandle instancedProgram{};
  ShaderProgramHandle listShader{};
  DeviceProgramHandle listProgram{};
  ShaderParam listParam{};
  GBufferProgram skinned{};
  bool skinnedAvailable = false;
  /// The palette last uploaded to the skinned program this view's pass,
  /// so a run of draws sharing a pose uploads it once.
  std::uint32_t lastBonePalette = 0xFFFFFFFFU;
};

} // namespace engine::renderer
