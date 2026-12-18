// Implements the forward programs' setup, reload and release and the
// shading-program registration declared in forward_programs.h, kept
// apart from the draws so a suite that draws forward links without the
// shader system.

#include "forward_programs.h"

#include "command_buffer_init_internal.h"
#include "texture_units.h"

#include "engine/core/logging.h"
#include "engine/core/vfs.h"
#include "engine/renderer/material.h"

#include <cstddef>
#include <cstdio>
#include <initializer_list>

namespace engine::renderer {

namespace {

/// The transforms, the material and its texture slots. REQUIRED: the
/// model, model-view-projection and normal matrices, the view-projection
/// (u_modelMatrix rather than u_model, which bgfx reserves), the albedo,
/// the opacity and the camera position the specular terms need; the rest
/// fall back to flat colour or their defaults.
bool resolve_surface_params(ForwardPrograms &programs, const RenderDevice *dev,
                            DeviceProgramHandle p) noexcept {
  bool ok = true;
  programs.modelLocation = required_param(&ok, dev, p, "u_modelMatrix");
  programs.mvpLocation = required_param(&ok, dev, p, "u_mvp");
  programs.normalMatrixLocation = required_param(&ok, dev, p, "u_normalMatrix");
  programs.viewProjectionLocation =
      required_param(&ok, dev, p, "u_viewProjection");
  programs.albedoLocation = required_param(&ok, dev, p, "u_albedo");
  programs.opacityLocation = required_param(&ok, dev, p, "u_opacity");
  programs.cameraPosLocation = required_param(&ok, dev, p, "u_cameraPos");
  programs.roughnessLocation = dev->shader_param(p, "u_roughness");
  programs.metallicLocation = dev->shader_param(p, "u_metallic");
  programs.emissiveLocation = dev->shader_param(p, "u_emissive");
  programs.hasAlbedoTextureLocation =
      dev->shader_param(p, "u_hasAlbedoTexture");
  programs.albedoMapLocation = dev->shader_param(p, "u_albedoMap");
  programs.hasMetallicRoughnessTextureLocation =
      dev->shader_param(p, "u_hasMetallicRoughnessTexture");
  programs.metallicRoughnessMapLocation =
      dev->shader_param(p, "u_metallicRoughnessMap");
  programs.hasEmissiveTextureLocation =
      dev->shader_param(p, "u_hasEmissiveTexture");
  programs.emissiveMapLocation = dev->shader_param(p, "u_emissiveMap");
  programs.hasOcclusionTextureLocation =
      dev->shader_param(p, "u_hasOcclusionTexture");
  programs.occlusionMapLocation = dev->shader_param(p, "u_occlusionMap");
  programs.hasOpacityTextureLocation =
      dev->shader_param(p, "u_hasOpacityTexture");
  programs.opacityMapLocation = dev->shader_param(p, "u_opacityMap");
  programs.alphaModeLocation = dev->shader_param(p, "u_alphaMode");
  programs.alphaCutoffLocation = dev->shader_param(p, "u_alphaCutoff");
  programs.uvTilingLocation = dev->shader_param(p, "u_uvTiling");
  programs.uvOffsetLocation = dev->shader_param(p, "u_uvOffset");
  programs.textureUvSetsLocation = dev->shader_param(p, "u_textureUvSets");
  return ok;
}

/// The view, time and environment parameters, all optional: the view
/// matrix only the cascade selection reads, the instancing toggle (the
/// bgfx port has none), the camera's forward direction, image-based
/// lighting and the reflection probe, the mesh's optional streams, the
/// foliage wind and both fogs.
void resolve_scene_params(ForwardPrograms &programs, const RenderDevice *dev,
                          DeviceProgramHandle p) noexcept {
  programs.viewLocation = dev->shader_param(p, "u_viewMatrix");
  programs.useInstancingLocation = dev->shader_param(p, "uUseInstancing");
  programs.timeLocation = dev->shader_param(p, "u_time");
  programs.cameraForwardOrthoLocation =
      dev->shader_param(p, "u_cameraForwardOrtho");
  programs.iblEnabledLoc = dev->shader_param(p, "uIblEnabled");
  programs.irradianceMapLoc = dev->shader_param(p, "uIrradianceMap");
  programs.prefilteredMapLoc = dev->shader_param(p, "uPrefilteredMap");
  programs.brdfLutLoc = dev->shader_param(p, "uBrdfLut");
  programs.prefilteredMipsLoc = dev->shader_param(p, "uPrefilteredMips");
  programs.probeBoxMinLoc = dev->shader_param(p, "uProbeBoxMin");
  programs.probeBoxMaxLoc = dev->shader_param(p, "uProbeBoxMax");
  programs.probeCenterLoc = dev->shader_param(p, "uProbeCenter");
  programs.meshStreams = mesh_stream_params(dev, p);
  programs.foliageWindStrengthLocation =
      dev->shader_param(p, "uFoliageWindStrength");
  programs.foliageWindFrequencyLocation =
      dev->shader_param(p, "uFoliageWindFrequency");
  programs.foliagePhaseLocation = dev->shader_param(p, "uFoliagePhase");
  programs.fogModeLocation = dev->shader_param(p, "uFogMode");
  programs.fogStartLocation = dev->shader_param(p, "uFogStart");
  programs.fogEndLocation = dev->shader_param(p, "uFogEnd");
  programs.fogDensityLocation = dev->shader_param(p, "uFogDensity");
  programs.fogColorLocation = dev->shader_param(p, "uFogColor");
  programs.heightFogEnabledLocation = dev->shader_param(p, "uHeightFogEnabled");
  programs.heightFogBaseHeightLocation =
      dev->shader_param(p, "uHeightFogBaseHeight");
  programs.heightFogDensityLocation = dev->shader_param(p, "uHeightFogDensity");
  programs.heightFogFalloffLocation = dev->shader_param(p, "uHeightFogFalloff");
  programs.heightFogStepCountLocation =
      dev->shader_param(p, "uHeightFogStepCount");
}

/// The light arrays, flat vec4 element arrays uploaded through
/// set_param_vec4_array; missing ones are warned about, since their lights
/// would be invisible.
void resolve_light_params(ForwardPrograms &programs,
                          const RenderDevice *dev) noexcept {
  const DeviceProgramHandle prog = programs.program;

  // Flat array vocabulary: packed vec4 element arrays shared by the
  // GLSL and bgfx shader ports, uploaded via set_param_vec4_array.
  programs.dirLightCountLocation = dev->shader_param(prog, "u_dirLightCount");
  programs.dirLightDirectionParam =
      dev->shader_param(prog, "u_dirLightDirection");
  programs.dirLightColorParam =
      dev->shader_param(prog, "u_dirLightColorIntensity");
  if (!programs.dirLightDirectionParam.valid() ||
      !programs.dirLightColorParam.valid()) {
    core::log_message(core::LogLevel::Warning, "renderer",
                      "PBR shader missing directional light arrays — "
                      "lights will be invisible");
  }

  programs.pointLightCountLocation =
      dev->shader_param(prog, "u_pointLightCount");
  programs.pointLightPosRadiusParam =
      dev->shader_param(prog, "u_pointLightPosRadius");
  programs.pointLightColorParam =
      dev->shader_param(prog, "u_pointLightColorIntensity");
  if (!programs.pointLightPosRadiusParam.valid() ||
      !programs.pointLightColorParam.valid()) {
    core::log_message(core::LogLevel::Warning, "renderer",
                      "PBR shader missing point light arrays — lights "
                      "will be invisible");
  }

  programs.spotLightCountLocation = dev->shader_param(prog, "u_spotLightCount");
  programs.spotLightPosRadiusParam =
      dev->shader_param(prog, "u_spotLightPosRadius");
  programs.spotLightDirInnerParam =
      dev->shader_param(prog, "u_spotLightDirInner");
  programs.spotLightColorParam =
      dev->shader_param(prog, "u_spotLightColorIntensity");
  programs.spotLightParamsParam = dev->shader_param(prog, "u_spotLightParams");
}

/// The shadow parameters, all optional: one atlas sampler and one
/// matrix array per shadow kind, packed vec4 payloads, and a sampler per
/// point shadow cube.
void resolve_shadow_params(ForwardPrograms &programs,
                           const RenderDevice *dev) noexcept {
  const DeviceProgramHandle prog = programs.program;
  char name[64] = {};

  programs.shadowEnabledLoc = dev->shader_param(prog, "uShadowEnabled");
  programs.receiveShadowsLocation = dev->shader_param(prog, "u_receiveShadows");
  programs.shadowAtlasLoc = dev->shader_param(prog, "uShadowAtlas");
  programs.shadowMatrixParam = dev->shader_param(prog, "uShadowMatrix");
  programs.cascadeSplitsParam = dev->shader_param(prog, "uCascadeSplits");

  programs.spotShadowEnabledLoc = dev->shader_param(prog, "uSpotShadowEnabled");
  programs.spotShadowAtlasLoc = dev->shader_param(prog, "uSpotShadowAtlas");
  programs.spotShadowMatrixParam = dev->shader_param(prog, "uSpotShadowMatrix");
  programs.spotShadowLightIdxParam =
      dev->shader_param(prog, "uSpotShadowLightIdxVec");

  programs.pointShadowEnabledLoc =
      dev->shader_param(prog, "uPointShadowEnabled");
  for (std::size_t i = 0U; i < kMaxPointShadowLights; ++i) {
    std::snprintf(name, sizeof(name), "uPointShadowMap%zu", i);
    programs.pointShadowMapLocs[i] = dev->shader_param(prog, name);
  }
  programs.pointShadowPosFarParam =
      dev->shader_param(prog, "uPointShadowPosFar");
  programs.pointShadowLightIdxParam =
      dev->shader_param(prog, "uPointShadowLightIdxVec");
}

/// Reads the physically-based program and its parameters; false when the
/// program or a required parameter is missing.
bool resolve_program(ForwardPrograms &programs,
                     const RenderDevice *dev) noexcept {
  programs.program = shader_device_program(programs.shader);
  const DeviceProgramHandle p = programs.program;
  if (p == kInvalidDeviceProgram) {
    return false;
  }
  const bool ok = resolve_surface_params(programs, dev, p);
  resolve_scene_params(programs, dev, p);
  resolve_light_params(programs, dev);
  resolve_shadow_params(programs, dev);
  return ok;
}

/// Re-reads every registered program, skinned siblings included, from
/// its handle, which a reload replaces and destroys.
void refresh_shading_programs(ForwardPrograms &programs) noexcept {
  // A reload destroys the device program behind a handle and links a new
  // one, so every cached device program is re-read from its handle. The
  // handles stored beside the programs exist for exactly this: without
  // it a recook leaves the flush binding programs the shader system has
  // destroyed, and because all three shipped variants cook from one
  // source, a single edit stales every forward draw in the frame rather
  // than one model's.
  for (std::size_t slot = 0U; slot < kMaxShadingPrograms; ++slot) {
    const ShaderProgramHandle handle = programs.shadingShaders[slot];
    if (handle == kInvalidShaderProgram) {
      continue;
    }
    // A reload that failed keeps the old program, so this reads the same
    // value back; a handle whose entry is gone reads invalid, and the
    // draws naming it fall back with the rest rather than binding a dead
    // program.
    programs.shadingPrograms[slot] = shader_device_program(handle);
  }
  for (std::size_t slot = 0U; slot < kMaxShadingPrograms; ++slot) {
    const ShaderProgramHandle handle = programs.skinnedShaders[slot];
    if (handle != kInvalidShaderProgram) {
      programs.skinnedPrograms[slot] = shader_device_program(handle);
    }
  }
}

/// The defines a forward variant asks for: `model`'s and `skinned`'s
/// where set, and PBR_FULL where the device has the samplers its shadow
/// and IBL sampling needs, so the cooked variant the manifest lists is
/// exactly the one requested: a missing stage variant falls back to the
/// stage's default binary in silence.
std::size_t variant_defines(ShaderDefine (&defines)[3], const char *model,
                            const char *sibling, bool full) noexcept {
  std::size_t count = 0U;
  if (sibling != nullptr) {
    defines[count++] = ShaderDefine{sibling, "1"};
  }
  if (model != nullptr) {
    defines[count++] = ShaderDefine{model, "1"};
  }
  if (full) {
    defines[count++] = ShaderDefine{"PBR_FULL", "1"};
  }
  return count;
}

/// One forward variant per shading model, with its define.
struct ModelVariant final {
  ShadingModel model;
  const char *define;
  const char *name;
};
constexpr ModelVariant kModelVariants[] = {
    {ShadingModel::Pbr, nullptr, "physically-based"},
    {ShadingModel::Toon, "ENGINE_SHADING_TOON", "toon"},
    {ShadingModel::Unlit, "ENGINE_SHADING_UNLIT", "unlit"}};

/// Loads and registers each shading model's program past the
/// physically-based one. Soft-fail per model: a model whose program does
/// not load leaves its slot empty and draws physically based, said once,
/// which is strictly better than refusing to start over an effect shader.
void load_model_programs(ForwardPrograms &programs, bool full) noexcept {
  for (const ModelVariant &variant : kModelVariants) {
    if (variant.define == nullptr) {
      continue;
    }
    ShaderDefine defines[3] = {};
    const std::size_t count =
        variant_defines(defines, variant.define, nullptr, full);
    // A preset's program id is its enumerator, so the id a document
    // resolves to and the id the program registers under are the same
    // value by construction.
    const ShadingProgramRegistration registered = register_shading_program(
        programs, shading_program_id(variant.model),
        load_configured_shader_variant("pbr.vert", "pbr.frag", defines, count));
    if (registered != ShadingProgramRegistration::Registered) {
      char message[192] = {};
      std::snprintf(message, sizeof(message),
                    "the %s shading program is not drawable (%s); those "
                    "materials draw as physically based",
                    variant.name,
                    (registered == ShadingProgramRegistration::NotAddressable)
                        ? "its id is past what a draw key can name"
                        : "it did not load");
      core::log_message(core::LogLevel::Warning, "renderer", message);
    }
  }
}

/// Loads the INSTANCED sibling where the program has no runtime
/// instancing toggle and the device instances. Its uniforms resolve
/// through the device's global-by-name registry, so it caches none.
void load_instanced(ForwardPrograms &programs, const RenderDevice *dev,
                    bool full) noexcept {
  if (programs.useInstancingLocation.valid() || !dev->caps.instancing) {
    return;
  }
  ShaderDefine defines[3] = {};
  const std::size_t count =
      variant_defines(defines, nullptr, "INSTANCED", full);
  programs.instancedShader =
      load_configured_shader_variant("pbr.vert", "pbr.frag", defines, count);
  programs.instancedProgram = shader_device_program(programs.instancedShader);
  if (programs.instancedProgram == kInvalidDeviceProgram) {
    core::log_message(core::LogLevel::Info, "renderer",
                      "instanced PBR program unavailable; batches draw per "
                      "command");
  }
}

/// Resolves the instance-list program and its list parameter; an invalid
/// program when either is gone.
void resolve_list(ForwardPrograms &programs, const RenderDevice *dev) noexcept {
  programs.listProgram = shader_device_program(programs.listShader);
  if (programs.listProgram == kInvalidDeviceProgram) {
    return;
  }
  bool ok = true;
  programs.listParam =
      required_param(&ok, dev, programs.listProgram, "u_instanceList");
  if (!ok) {
    programs.listProgram = kInvalidDeviceProgram;
  }
}

/// Loads the INSTANCE_LIST sibling, where the device dispatches the culls
/// that write its lists; it reads them on units 5 and 6
/// (kForwardListedUnits), clear of the image-based light's samplers.
void load_list(ForwardPrograms &programs, const RenderDevice *dev,
               bool full) noexcept {
  if (!dev->caps.compute || !dev->caps.drawIndirect) {
    return;
  }
  const ShaderDefine defines[3] = {ShaderDefine{"INSTANCED", "1"},
                                   ShaderDefine{"INSTANCE_LIST", "1"},
                                   ShaderDefine{"PBR_FULL", "1"}};
  programs.listShader = load_configured_shader_variant("pbr.vert", "pbr.frag",
                                                       defines, full ? 3U : 2U);
  resolve_list(programs, dev);
  if (programs.listProgram == kInvalidDeviceProgram) {
    core::log_message(core::LogLevel::Warning, "renderer",
                      "instance-list forward program unavailable; mesh "
                      "scatters draw as draw commands instead of GPU "
                      "instance sets");
  }
}

/// Loads each shading model's skinned sibling, where the device uploads
/// the mat4 arrays a palette needs. Skinning belongs to the mesh, not the
/// render path: a toon, unlit or transparent skinned surface, and every
/// skinned surface on a device without the deferred path, draws forward.
/// Soft-fail per model: its skinned meshes draw in bind pose, said once.
void load_skinned(ForwardPrograms &programs, const RenderDevice *dev,
                  bool full) noexcept {
  if (dev->set_param_mat4_array == nullptr) {
    return;
  }
  for (const ModelVariant &variant : kModelVariants) {
    ShaderDefine defines[3] = {};
    const std::size_t count =
        variant_defines(defines, variant.define, "SKINNED", full);
    const std::uint8_t id = shading_program_id(variant.model);
    if (register_skinned_shading_program(
            programs, id,
            load_configured_shader_variant("pbr.vert", "pbr.frag", defines,
                                           count)) !=
        ShadingProgramRegistration::Registered) {
      char message[160] = {};
      std::snprintf(message, sizeof(message),
                    "the skinned %s forward program did not load; those "
                    "skinned meshes draw in bind pose",
                    variant.name);
      core::log_message(core::LogLevel::Warning, "renderer", message);
      continue;
    }
    if (!programs.bonesParam.valid()) {
      programs.bonesParam =
          dev->shader_param(programs.skinnedPrograms[id], "u_bones");
    }
  }
}

/// The program id past the presets `surface` was claimed under, or 0.
std::uint8_t find_authored_id(const ForwardPrograms &programs,
                              std::uint64_t surface) noexcept {
  for (std::size_t id = kShadingModelCount; id < kMaxShadingPrograms; ++id) {
    if (programs.authoredSurfaces[id] == surface) {
      return static_cast<std::uint8_t>(id);
    }
  }
  return 0U;
}

/// The first program id past the presets no surface has claimed, or 0.
std::uint8_t free_authored_id(const ForwardPrograms &programs) noexcept {
  return find_authored_id(programs, 0U);
}

/// Loads `surfacePath`'s forward variant, `sibling`'s where set: the
/// shared vertex stage with the surface's cooked fragment.
ShaderProgramHandle load_authored_variant(const ForwardPrograms &programs,
                                          const char *surfacePath,
                                          const char *sibling) noexcept {
  ShaderDefine defines[3] = {};
  const std::size_t count =
      variant_defines(defines, nullptr, sibling, programs.fullVariants);
  return load_configured_vertex_variant("pbr.vert", surfacePath, defines,
                                        count);
}

/// The stamp of `surfacePath`'s last finished cook: the modification time
/// of the cook's index, which the surface cook writes after every binary,
/// so a cook caught halfway has not moved it. 0 for none.
std::int64_t authored_stamp(const char *surfacePath) noexcept {
  char base[512] = {};
  char index[520] = {};
  if (!cooked_shader_base_path(surfacePath, base, sizeof(base)) ||
      (std::snprintf(index, sizeof(index), "%s.index", base) <= 0)) {
    return 0;
  }
  return core::vfs_file_mtime(index);
}

/// Loads and registers id `id`'s program and skinned sibling from
/// `surfacePath`'s cook, noting the cook it read; whether the program
/// loaded.
bool load_authored_program(ForwardPrograms &programs, std::uint8_t id,
                           const char *surfacePath) noexcept {
  programs.authoredStamps[id] = authored_stamp(surfacePath);
  const bool loaded =
      register_shading_program(
          programs, id,
          load_authored_variant(programs, surfacePath, nullptr)) ==
      ShadingProgramRegistration::Registered;
  static_cast<void>(register_skinned_shading_program(
      programs, id, load_authored_variant(programs, surfacePath, "SKINNED")));
  return loaded;
}

/// Brings claimed id `id` up to its surface's latest cook, once per cook
/// (authoredStamps): a program that did not load is tried again, and a
/// loaded one the shader system relinks from the new binaries on its own
/// poll. `*outNewCook` is whether the id is loaded on a cook it was not
/// on before. Whether the program is loaded.
bool refresh_authored_program(ForwardPrograms &programs, std::uint8_t id,
                              const char *surfacePath,
                              bool *outNewCook) noexcept {
  const bool loaded = programs.shadingShaders[id] != kInvalidShaderProgram;
  const std::int64_t stamp = authored_stamp(surfacePath);
  if (stamp == programs.authoredStamps[id]) {
    return loaded;
  }
  if (loaded) {
    programs.authoredStamps[id] = stamp;
    *outNewCook = true;
    return true;
  }
  if (!load_authored_program(programs, id, surfacePath)) {
    return false;
  }
  *outNewCook = true;
  char message[384] = {};
  std::snprintf(message, sizeof(message),
                "authored surface '%s' loaded once its cook appeared",
                surfacePath);
  core::log_message(core::LogLevel::Info, "renderer", message);
  return true;
}

} // namespace

AcquiredProgram acquire_authored_shading_program(ForwardPrograms &programs,
                                                 std::uint64_t surface,
                                                 const char *surfacePath,
                                                 bool *outNewCook) noexcept {
  *outNewCook = false;
  if ((surface == 0U) || (surfacePath == nullptr)) {
    return AcquiredProgram{};
  }
  if (const std::uint8_t claimed = find_authored_id(programs, surface);
      claimed != 0U) {
    return AcquiredProgram{
        claimed,
        refresh_authored_program(programs, claimed, surfacePath, outNewCook)};
  }
  const std::uint8_t id = free_authored_id(programs);
  if (id == 0U) {
    if (!programs.authoredIdsExhaustedLogged) {
      programs.authoredIdsExhaustedLogged = true;
      core::log_message(core::LogLevel::Warning, "renderer",
                        "every shading program id is claimed; materials "
                        "naming another authored surface draw with their "
                        "shading model");
    }
    return AcquiredProgram{};
  }
  programs.authoredSurfaces[id] = surface;
  *outNewCook = load_authored_program(programs, id, surfacePath);
  return AcquiredProgram{id, *outNewCook};
}

ShadingProgramRegistration
register_shading_program(ForwardPrograms &programs, std::uint8_t programId,
                         ShaderProgramHandle handle) noexcept {
  // A program past the key's reach cannot be drawn: the sort key has no
  // room to name it, so an entry for it would either be unreachable or,
  // if anything masked the id into range, would answer for whoever owns
  // that range. Refusing here is the last point where the caller still
  // knows which program it was.
  if (!shading_program_id_is_addressable(programId)) {
    return ShadingProgramRegistration::NotAddressable;
  }
  // An invalid handle would store as an empty entry, which already means
  // "nothing registered here". Storing one would claim the id while
  // reading as unclaimed, so the refresh below would skip it and a later
  // registration could not be told from a first one.
  if (handle == kInvalidShaderProgram) {
    return ShadingProgramRegistration::ProgramUnavailable;
  }
  const std::size_t slot = static_cast<std::size_t>(programId);
  programs.shadingShaders[slot] = handle;
  programs.shadingPrograms[slot] = shader_device_program(handle);
  return ShadingProgramRegistration::Registered;
}

ShadingProgramRegistration
register_skinned_shading_program(ForwardPrograms &programs,
                                 std::uint8_t programId,
                                 ShaderProgramHandle handle) noexcept {
  if (!shading_program_id_is_addressable(programId)) {
    return ShadingProgramRegistration::NotAddressable;
  }
  if (handle == kInvalidShaderProgram) {
    return ShadingProgramRegistration::ProgramUnavailable;
  }
  const std::size_t slot = static_cast<std::size_t>(programId);
  programs.skinnedShaders[slot] = handle;
  programs.skinnedPrograms[slot] = shader_device_program(handle);
  return ShadingProgramRegistration::Registered;
}

bool init_forward_programs(ForwardPrograms &programs,
                           const RenderDevice *dev) noexcept {
  if (dev == nullptr) {
    return false;
  }
  // The PBR_FULL variant carries forward shadow and IBL sampling on the
  // shared unit map, which tops out at kIblBrdfLutUnit (15), so any
  // 16-unit device, WebGL2's floor included, selects it; a rarer device
  // under that budget takes the reduced default, whose shadow=1 and
  // constant-ambient paths stay correct.
  const bool full = dev->caps.maxTextureSamplers >
                    static_cast<std::uint16_t>(kIblBrdfLutUnit);
  programs.fullVariants = full;
  ShaderDefine defines[3] = {};
  const std::size_t count = variant_defines(defines, nullptr, nullptr, full);
  programs.shader =
      load_configured_shader_variant("pbr.vert", "pbr.frag", defines, count);
  programs.available = resolve_program(programs, dev);
  if (!programs.available) {
    core::log_message(core::LogLevel::Error, "renderer",
                      (programs.shader == kInvalidShaderProgram)
                          ? "failed to load PBR shader program"
                          : "failed to locate required PBR shader uniforms");
    return false;
  }
  static_cast<void>(register_shading_program(
      programs, shading_program_id(ShadingModel::Pbr), programs.shader));
  load_model_programs(programs, full);
  load_instanced(programs, dev, full);
  load_list(programs, dev, full);
  load_skinned(programs, dev, full);
  return true;
}

bool resolve_forward_programs(ForwardPrograms &programs,
                              const RenderDevice *dev) noexcept {
  refresh_shading_programs(programs);
  programs.instancedProgram = shader_device_program(programs.instancedShader);
  resolve_list(programs, dev);
  programs.available = resolve_program(programs, dev);
  return programs.available;
}

void release_forward_programs(ForwardPrograms &programs,
                              const RenderDevice *) noexcept {
  // The physically-based entry of the table is a second reference to
  // `shader`, so each handle is destroyed once.
  for (std::size_t slot = 0U; slot < kMaxShadingPrograms; ++slot) {
    const ShaderProgramHandle shader = programs.shadingShaders[slot];
    if ((shader != kInvalidShaderProgram) && (shader != programs.shader)) {
      destroy_shader_program(shader);
    }
    if (programs.skinnedShaders[slot] != kInvalidShaderProgram) {
      destroy_shader_program(programs.skinnedShaders[slot]);
    }
  }
  for (const ShaderProgramHandle shader :
       {programs.shader, programs.instancedShader, programs.listShader}) {
    if (shader != kInvalidShaderProgram) {
      destroy_shader_program(shader);
    }
  }
  programs = ForwardPrograms{};
}

} // namespace engine::renderer
