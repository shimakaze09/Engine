// Implements the G-buffer pass's program setup, reload and release
// declared in gbuffer_pass.h, kept apart from its flush so a suite that
// draws the pass links without the shader system.

#include "gbuffer_pass.h"

#include "command_buffer_init_internal.h"

#include "engine/core/logging.h"

#include <initializer_list>

namespace engine::renderer {

namespace {

/// Reads the texture-backed material slots, all optional.
MaterialTextureUniformLocs material_params(const RenderDevice *dev,
                                           DeviceProgramHandle p) noexcept {
  return MaterialTextureUniformLocs{
      dev->shader_param(p, "uHasMetallicRoughnessTexture"),
      dev->shader_param(p, "uMetallicRoughnessTexture"),
      dev->shader_param(p, "uHasEmissiveTexture"),
      dev->shader_param(p, "uEmissiveTexture"),
      dev->shader_param(p, "uHasOcclusionTexture"),
      dev->shader_param(p, "uOcclusionTexture"),
      dev->shader_param(p, "uHasOpacityTexture"),
      dev->shader_param(p, "uOpacityTexture"),
      dev->shader_param(p, "uAlphaMode"),
      dev->shader_param(p, "uAlphaCutoff"),
      dev->shader_param(p, "uUvTiling"),
      dev->shader_param(p, "uUvOffset"),
      dev->shader_param(p, "uTextureUvSets")};
}

/// Reads `program`'s device program and its parameters; false when the
/// program or a required parameter is missing. `skinned` requires the
/// bone palette too.
bool resolve_program(GBufferProgram &program, const RenderDevice *dev,
                     bool skinned) noexcept {
  program.program = shader_device_program(program.shader);
  const DeviceProgramHandle p = program.program;
  if (p == kInvalidDeviceProgram) {
    return false;
  }
  bool ok = true;
  program.model = required_param(&ok, dev, p, "uModel");
  program.view = required_param(&ok, dev, p, "uView");
  program.projection = required_param(&ok, dev, p, "uProjection");
  program.normalMatrix = required_param(&ok, dev, p, "uNormalMatrix");
  program.albedo = required_param(&ok, dev, p, "uAlbedo");
  program.renderLayers = required_param(&ok, dev, p, "uRenderLayers");
  program.surfaceFlags = required_param(&ok, dev, p, "uSurfaceFlags");
  program.useInstancing = dev->shader_param(p, "uUseInstancing");
  program.time = dev->shader_param(p, "uTime");
  program.foliageWindStrength = dev->shader_param(p, "uFoliageWindStrength");
  program.foliageWindFrequency = dev->shader_param(p, "uFoliageWindFrequency");
  program.foliagePhase = dev->shader_param(p, "uFoliagePhase");
  program.hasAlbedoTexture = dev->shader_param(p, "uHasAlbedoTexture");
  program.albedoTexture = dev->shader_param(p, "uAlbedoTexture");
  program.metallic = dev->shader_param(p, "uMetallic");
  program.roughness = dev->shader_param(p, "uRoughness");
  program.ambientOcclusion = dev->shader_param(p, "uAO");
  program.emissive = dev->shader_param(p, "uEmissive");
  program.material = material_params(dev, p);
  program.streams = mesh_stream_params(dev, p);
  if (skinned) {
    program.bones = required_param(&ok, dev, p, "uBones");
  }
  return ok;
}

/// Loads the static program's INSTANCED sibling, where the static program
/// has no instancing toggle and the device instances. Its uniforms
/// resolve through the device's global-by-name registry, so it caches
/// none.
void load_instanced(GBufferPassResources &pass,
                    const RenderDevice *dev) noexcept {
  if (pass.base.useInstancing.valid() || !dev->caps.instancing) {
    return;
  }
  const ShaderDefine instanced{"INSTANCED", "1"};
  pass.instancedShader = load_configured_shader_variant(
      "gbuffer.vert", "gbuffer.frag", &instanced, 1U);
  pass.instancedProgram = shader_device_program(pass.instancedShader);
  if (pass.instancedProgram == kInvalidDeviceProgram) {
    core::log_message(core::LogLevel::Info, "renderer",
                      "instanced G-buffer program unavailable; batches "
                      "draw per command");
  }
}

/// Resolves the instance-list program and its list parameter; an invalid
/// program when either is gone.
void resolve_list(GBufferPassResources &pass,
                  const RenderDevice *dev) noexcept {
  pass.listProgram = shader_device_program(pass.listShader);
  if (pass.listProgram == kInvalidDeviceProgram) {
    return;
  }
  bool ok = true;
  pass.listParam = required_param(&ok, dev, pass.listProgram, "u_instanceList");
  if (!ok) {
    pass.listProgram = kInvalidDeviceProgram;
  }
}

/// Loads the INSTANCE_LIST sibling, where the device dispatches the culls
/// that write its lists.
void load_list(GBufferPassResources &pass, const RenderDevice *dev) noexcept {
  if (!dev->caps.compute || !dev->caps.drawIndirect) {
    return;
  }
  const ShaderDefine list{"INSTANCE_LIST", "1"};
  pass.listShader =
      load_configured_shader_variant("gbuffer.vert", "gbuffer.frag", &list, 1U);
  resolve_list(pass, dev);
  if (pass.listProgram == kInvalidDeviceProgram) {
    core::log_message(core::LogLevel::Warning, "renderer",
                      "instance-list G-buffer program unavailable; GPU "
                      "instance sets are not drawn");
  }
}

/// Loads the skinned program, where the device uploads the mat4 arrays its
/// palette needs.
void load_skinned(GBufferPassResources &pass,
                  const RenderDevice *dev) noexcept {
  if (dev->set_param_mat4_array == nullptr) {
    return;
  }
  const ShaderDefine skinned{"SKINNED", "1"};
  pass.skinned.shader = load_configured_shader_variant(
      "gbuffer.vert", "gbuffer.frag", &skinned, 1U);
  pass.skinnedAvailable = resolve_program(pass.skinned, dev, true);
  if (!pass.skinnedAvailable) {
    core::log_message(core::LogLevel::Warning, "renderer",
                      "skinned G-buffer shader not available; skinned "
                      "meshes draw in bind pose");
  }
}

} // namespace

bool resolve_gbuffer_pass(GBufferPassResources &pass,
                          const RenderDevice *dev) noexcept {
  pass.available = resolve_program(pass.base, dev, false);
  pass.instancedProgram = shader_device_program(pass.instancedShader);
  resolve_list(pass, dev);
  pass.skinnedAvailable = (pass.skinned.shader != kInvalidShaderProgram) &&
                          resolve_program(pass.skinned, dev, true);
  return pass.available;
}

bool init_gbuffer_pass(GBufferPassResources &pass,
                       const RenderDevice *dev) noexcept {
  if (!device_runs_deferred(dev)) {
    return false;
  }
  pass.base.shader =
      load_configured_shader_program("gbuffer.vert", "gbuffer.frag");
  pass.available = resolve_program(pass.base, dev, false);
  if (!pass.available) {
    core::log_message(core::LogLevel::Warning, "renderer",
                      "G-buffer: its program is unavailable; views draw "
                      "forward");
    return false;
  }
  load_instanced(pass, dev);
  load_list(pass, dev);
  load_skinned(pass, dev);
  return true;
}

void release_gbuffer_pass(GBufferPassResources &pass,
                          const RenderDevice *) noexcept {
  for (const ShaderProgramHandle shader :
       {pass.base.shader, pass.instancedShader, pass.listShader,
        pass.skinned.shader}) {
    if (shader != kInvalidShaderProgram) {
      destroy_shader_program(shader);
    }
  }
  pass = GBufferPassResources{};
}

} // namespace engine::renderer
