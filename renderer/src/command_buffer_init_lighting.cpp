// Implements the soft-fail deferred-pipeline initialization (cvars,
// G-Buffer, lighting and debug programs with their uniforms) and the
// cascade/spot/point shadow depth programs.
#include "command_buffer_flush_internal.h"
#include "command_buffer_ibl.h"
#include "command_buffer_math.h"
#include "command_buffer_post_resources.h"
#include "command_buffer_sky.h"

#include <algorithm>
#include <array>
#include <cmath>
#include <cstddef>
#include <cstdint>
#include <cstdio>
#include <cstring>
#include <vector>

#include "command_buffer_init_internal.h"
#include "engine/core/cvar.h"
#include "engine/core/logging.h"
#include "engine/core/platform.h"
#include "engine/math/mat4.h"
#include "engine/math/transform.h"
#include "engine/renderer/camera.h"
#include "engine/renderer/gpu_profiler.h"
#include "engine/renderer/light_culling.h"
#include "engine/renderer/mesh_loader.h"
#include "engine/renderer/pass_resources.h"
#include "engine/renderer/post_process_stack.h"
#include "engine/renderer/render_device.h"
#include "engine/renderer/shader_system.h"
#include "engine/renderer/shadow_map.h"
#include "engine/renderer/texture_loader.h"
#include "shadow_masked_programs.h"

namespace engine::renderer {

// REQUIRED: u_lightMVP (the CPU pre-multiplies the model matrix into
// it). OPTIONAL: u_model, a compatibility lookup shadow_depth.vert does
// not declare today; the upload is guarded on a resolved location.
bool resolve_shadow_depth_program_state(BackendState &backend,
                                        const RenderDevice *dev) noexcept {
  backend.shadowDepthProgram =
      shader_device_program(backend.shadowDepthShaderHandle);
  const DeviceProgramHandle prog = backend.shadowDepthProgram;
  if (prog == kInvalidDeviceProgram) {
    return false;
  }
  bool ok = true;
  backend.shadowLightMvpLoc = required_param(&ok, dev, prog, "u_lightMVP");
  // u_modelMatrix, not u_model: bgfx reserves the latter.
  backend.shadowModelLoc = dev->shader_param(prog, "u_modelMatrix");
  return ok;
}

// REQUIRED: all four uniforms — the cubemap face MVP, the model matrix
// the fragment distance needs, and the light position/far plane the
// depth normalization divides by. No OPTIONAL uniforms.
bool resolve_shadow_depth_point_program_state(
    BackendState &backend, const RenderDevice *dev) noexcept {
  backend.shadowDepthPointProgram =
      shader_device_program(backend.shadowDepthPointShaderHandle);
  const DeviceProgramHandle prog = backend.shadowDepthPointProgram;
  if (prog == kInvalidDeviceProgram) {
    return false;
  }
  bool ok = true;
  backend.shadowPointLightMvpLoc =
      required_param(&ok, dev, prog, "u_lightMVP");
  backend.shadowPointModelLoc =
      required_param(&ok, dev, prog, "u_modelMatrix");
  backend.shadowPointLightPosLoc =
      required_param(&ok, dev, prog, "u_lightPos");
  backend.shadowPointFarPlaneLoc =
      required_param(&ok, dev, prog, "u_farPlane");
  return ok;
}

// REQUIRED: u_lightMVP and the BonePalette block binding — without the
// palette the variant renders bind-pose depth, which the static program
// already provides. On failure the cached program id is zeroed because
// skinned shadow draws gate on it rather than on an availability flag.
bool resolve_shadow_depth_skinned_program_state(
    BackendState &backend, const RenderDevice *dev) noexcept {
  backend.shadowDepthSkinnedProgram =
      shader_device_program(backend.shadowDepthSkinnedShaderHandle);
  const DeviceProgramHandle skinnedShadowProg = backend.shadowDepthSkinnedProgram;
  if (skinnedShadowProg == kInvalidDeviceProgram) {
    return false;
  }
  bool ok = true;
  backend.shadowSkinnedLightMvpLoc =
      required_param(&ok, dev, skinnedShadowProg, "u_lightMVP");
  backend.shadowSkinnedBonesParam =
      dev->shader_param(skinnedShadowProg, "uBones");
  if (!backend.shadowSkinnedBonesParam.valid()) {
    ok = false;
  }
  if (!ok) {
    backend.shadowDepthSkinnedProgram = kInvalidDeviceProgram;
  }
  return ok;
}

bool device_runs_deferred(const RenderDevice *dev) noexcept {
  return (dev != nullptr) && (dev->caps.maxTextureSamplers >=
                              static_cast<std::uint16_t>(kIblBrdfLutUnit + 1));
}

void init_backend_lighting(BackendState &backend,
                           const RenderDevice *dev) noexcept {
  // Register CVars for deferred rendering.
  core::cvar_register_bool("r_deferred", true, "Enable deferred rendering");
  core::cvar_register_int(
      "r_gbuffer_debug", 0,
      "G-Buffer debug mode (0=off, 1=albedo, 2=normals, "
      "3=metallic, 4=roughness, 5=emissive, 6=AO, 7=depth)");
  core::cvar_register_int(
      "r_tile_table_max_dimension", 0,
      "Diagnostic: lay the tiled-light table out as if the device's texture "
      "limit were this many texels (0 = the device's own limit; never "
      "raises it). Reproduces a 6K/8K drawable's wrapped table on an "
      "ordinary display");
  core::cvar_register_string("r_fog_mode", "exp2",
                             "Distance fog mode: off, linear, exp, exp2");
  core::cvar_register_float("r_fog_start", 25.0F,
                            "Linear distance fog start");
  core::cvar_register_float("r_fog_end", 150.0F,
                            "Linear distance fog end");
  core::cvar_register_float("r_fog_density", 0.01F,
                            "Exponential distance fog density");
  core::cvar_register_string("r_fog_color", "0.55 0.65 0.75",
                             "Distance fog RGB color");
  // Off by default: at ground level it greys every material; the
  // editor's Rendering panel is where an author turns it on.
  core::cvar_register_bool("r_height_fog", false, "Enable height fog");
  core::cvar_register_float("r_height_fog_base", 0.0F,
                            "Height fog base world Y");
  core::cvar_register_float("r_height_fog_density", 0.015F,
                            "Height fog density at base height");
  core::cvar_register_float("r_height_fog_falloff", 0.08F,
                            "Height fog exponential falloff above base");
  core::cvar_register_int("r_height_fog_steps", 8,
                          "Height fog ray-march step count");
  // The deferred path's programs are its passes' (gbuffer_pass.h and
  // deferred_lighting_pass.h); a device that cannot run them draws forward.
  if (!device_runs_deferred(dev)) {
    char msg[160] = {};
    std::snprintf(msg, sizeof(msg),
                  "deferred path unavailable: device supports %u sampler "
                  "units, deferred lighting needs %u — forward path active",
                  static_cast<unsigned>(dev->caps.maxTextureSamplers),
                  static_cast<unsigned>(kIblBrdfLutUnit + 1));
    core::log_message(core::LogLevel::Info, "renderer", msg);
  } else if (!dev->caps.depthBlit) {
    // Depth-seed pass for backends without a depth blit (seed_scene_depth):
    // without it the sky depth-tests against a cleared buffer and covers
    // the deferred world. Soft-fail.
    const ShaderProgramHandle depthCopy =
        load_configured_shader_program("fullscreen.vert", "depth_copy.frag");
    if (depthCopy != kInvalidShaderProgram) {
      backend.depthCopyShaderHandle = depthCopy;
      backend.depthCopyProgram = shader_device_program(depthCopy);
      backend.depthCopyDepthLoc =
          dev->shader_param(backend.depthCopyProgram, "uDepth");
    } else {
      core::log_message(core::LogLevel::Warning, "renderer",
                        "depth-seed program unavailable — sky will "
                        "overdraw deferred output on this backend");
    }
  }

  // Shadow depth shader (soft-fail: shadows simply disabled).
  core::cvar_register_bool("r_shadows", true, "Enable cascaded shadow maps");
  core::cvar_register_float("r_shadow_lambda", 0.75F,
                            "CSM cascade split blend (0=uniform, 1=log)");
  core::cvar_register_bool("r_shadow_cache", true,
                           "Reuse directional shadow maps when unchanged");
  core::cvar_register_bool(
      "r_shadow_debug", false,
      "Log when shadow casters are dropped due to slot limits");
  {
    const ShaderProgramHandle shadowShader = load_configured_shader_program(
        "shadow_depth.vert", "shadow_depth.frag");
    if (shadowShader != kInvalidShaderProgram) {
      backend.shadowDepthShaderHandle = shadowShader;
      if (resolve_shadow_depth_program_state(backend, dev)) {
        if (initialize_shadow_maps(backend.shadowState)) {
          backend.shadowAvailable = true;
        } else {
          core::log_message(
              core::LogLevel::Warning, "renderer",
              "shadow map FBO creation failed — shadows disabled");
        }
      } else {
        backend.shadowDepthShaderHandle = ShaderProgramHandle{};
        destroy_shader_program(shadowShader);
      }
    } else {
      core::log_message(core::LogLevel::Warning, "renderer",
                        "shadow depth shader not available — shadows disabled");
    }
  }

  // Spot light shadow maps (soft-fail: spot shadows simply disabled).
  core::cvar_register_bool("r_spot_shadows", true,
                           "Enable spot light shadow maps");
  if (backend.shadowAvailable) {
    if (initialize_spot_shadow_maps(backend.spotShadowState)) {
      backend.spotShadowAvailable = true;
    } else {
      core::log_message(
          core::LogLevel::Warning, "renderer",
          "spot shadow FBO creation failed — spot shadows disabled");
    }
  }

  // Point light cubemap shadow maps (soft-fail).
  core::cvar_register_bool("r_point_shadows", true,
                           "Enable point light cubemap shadow maps");
  {
    const ShaderProgramHandle pointShader =
        load_configured_shader_program("shadow_depth_point.vert",
                            "shadow_depth_point.frag");
    if (pointShader != kInvalidShaderProgram) {
      backend.shadowDepthPointShaderHandle = pointShader;
      if (resolve_shadow_depth_point_program_state(backend, dev)) {
        if (initialize_point_shadow_maps(backend.pointShadowState)) {
          backend.pointShadowAvailable = true;
        } else {
          core::log_message(core::LogLevel::Warning, "renderer",
                            "point shadow cubemap creation failed — disabled");
        }
      } else {
        backend.shadowDepthPointShaderHandle = ShaderProgramHandle{};
        destroy_shader_program(pointShader);
      }
    } else {
      core::log_message(core::LogLevel::Warning, "renderer",
                        "point shadow shader not available — disabled");
    }
  }

  // Skinned shadow casters (soft-fail: they cast bind-pose shadows).
  // Palettes upload as plain mat4 arrays into each skinned program, so no
  // uniform buffer (and no caps.uniformBlocks dependency) remains. The
  // variant only needs shadows, because a skinned mesh casts from its pose
  // whichever path lights it; the skinned G-buffer program is the
  // G-buffer pass's (gbuffer_pass.h).
  if (dev->set_param_mat4_array != nullptr) {
    const ShaderDefine skinnedDefine{"SKINNED", "1"};
    if (backend.shadowAvailable) {
      const ShaderProgramHandle skinnedShadowShader =
          load_configured_shader_variant(
              "shadow_depth.vert", "shadow_depth.frag", &skinnedDefine, 1U);
      backend.shadowDepthSkinnedShaderHandle = skinnedShadowShader;
      if (!resolve_shadow_depth_skinned_program_state(backend, dev)) {
        if (skinnedShadowShader != kInvalidShaderProgram) {
          destroy_shader_program(skinnedShadowShader);
        }
        backend.shadowDepthSkinnedShaderHandle = ShaderProgramHandle{};
        backend.shadowDepthSkinnedProgram = kInvalidDeviceProgram;
        core::log_message(core::LogLevel::Warning, "renderer",
                          "skinned shadow shader not available — skinned "
                          "meshes cast bind-pose shadows");
      }
    }
  }

  // Alpha-mask shadow casters, for whichever shadow families came up.
  init_masked_shadow_programs(backend, dev);
}

} // namespace engine::renderer
