// Implements the soft-fail post and overlay program initialization:
// FXAA, the bloom pyramid programs with their tonemap integration
// uniforms, SSAO with its kernel and noise, debug lines, and the
// auto-exposure luminance chain.
#include "command_buffer_ibl.h"
#include "command_buffer_math.h"
#include "command_buffer_post_resources.h"
#include "command_buffer_sky.h"
#include "particle_pass.h"
#include "dof_pass.h"
#include "motion_blur_pass.h"
#include "taa_pass.h"
#include "velocity_pass.h"

#include <algorithm>
#include <array>
#include <cmath>
#include <cstddef>
#include <cstdint>
#include <cstdio>
#include <cstring>
#include <vector>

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
#include "command_buffer_init_internal.h"

namespace engine::renderer {

// REQUIRED: both uniforms — the input sampler and the texel size the
// edge taps offset by. On failure the cached program id is zeroed
// because the FXAA pass gates on it rather than on an availability flag.
bool resolve_fxaa_program_state(BackendState &backend,
                                const RenderDevice *dev) noexcept {
  backend.fxaaProgram = shader_device_program(backend.fxaaShaderHandle);
  const DeviceProgramHandle fxaaProg = backend.fxaaProgram;
  if (fxaaProg == kInvalidDeviceProgram) {
    return false;
  }
  bool ok = true;
  backend.fxaaInputTextureLocation =
      required_param(&ok, dev, fxaaProg, "u_inputTexture");
  backend.fxaaTexelSizeLocation =
      required_param(&ok, dev, fxaaProg, "u_texelSize");
  if (!ok) {
    backend.fxaaProgram = kInvalidDeviceProgram;
  }
  return ok;
}

// REQUIRED per program: every uniform (input sampler plus threshold or
// filter texel size — a dropped upload reads as 0 and breaks the
// pyramid). A failing program's cached id is zeroed because the bloom
// pass gates on all three ids rather than on an availability flag.
bool resolve_bloom_program_state(BackendState &backend,
                                 const RenderDevice *dev) noexcept {
  bool ok = true;
  if (backend.bloomThresholdShaderHandle != kInvalidShaderProgram) {
    backend.bloomThresholdProgram =
        shader_device_program(backend.bloomThresholdShaderHandle);
    const DeviceProgramHandle prog = backend.bloomThresholdProgram;
    bool programOk = prog != kInvalidDeviceProgram;
    if (programOk) {
      backend.bloomThreshSceneColorLoc =
          required_param(&programOk, dev, prog, "u_sceneColor");
      backend.bloomThreshThresholdLoc =
          required_param(&programOk, dev, prog, "u_threshold");
    }
    if (!programOk) {
      backend.bloomThresholdProgram = kInvalidDeviceProgram;
      ok = false;
    }
  }
  if (backend.bloomDownsampleShaderHandle != kInvalidShaderProgram) {
    backend.bloomDownsampleProgram =
        shader_device_program(backend.bloomDownsampleShaderHandle);
    const DeviceProgramHandle prog = backend.bloomDownsampleProgram;
    bool programOk = prog != kInvalidDeviceProgram;
    if (programOk) {
      backend.bloomDownInputLoc =
          required_param(&programOk, dev, prog, "u_input");
      backend.bloomDownTexelSizeLoc =
          required_param(&programOk, dev, prog, "u_texelSize");
    }
    if (!programOk) {
      backend.bloomDownsampleProgram = kInvalidDeviceProgram;
      ok = false;
    }
  }
  if (backend.bloomUpsampleShaderHandle != kInvalidShaderProgram) {
    backend.bloomUpsampleProgram =
        shader_device_program(backend.bloomUpsampleShaderHandle);
    const DeviceProgramHandle prog = backend.bloomUpsampleProgram;
    bool programOk = prog != kInvalidDeviceProgram;
    if (programOk) {
      backend.bloomUpInputLoc =
          required_param(&programOk, dev, prog, "u_input");
      backend.bloomUpTexelSizeLoc =
          required_param(&programOk, dev, prog, "u_texelSize");
    }
    if (!programOk) {
      backend.bloomUpsampleProgram = kInvalidDeviceProgram;
      ok = false;
    }
  }
  return ok;
}

// REQUIRED: every scalar/matrix uniform (radius and bias upload from
// cvars each frame; dropped uploads read as 0 and null the occlusion
// term) and kernel element u_samples[0]; higher kernel elements stay
// OPTIONAL because a driver may legitimately trim the active array.
// Blur: both uniforms REQUIRED.
bool resolve_ssao_program_state(BackendState &backend,
                                const RenderDevice *dev) noexcept {
  bool ok = true;
  if (backend.ssaoShaderHandle != kInvalidShaderProgram) {
    backend.ssaoProgram = shader_device_program(backend.ssaoShaderHandle);
    const DeviceProgramHandle prog = backend.ssaoProgram;
    if (prog != kInvalidDeviceProgram) {
      backend.ssaoDepthLoc = required_param(&ok, dev, prog, "u_gBufferDepth");
      backend.ssaoNormalLoc =
          required_param(&ok, dev, prog, "u_gBufferNormal");
      backend.ssaoNoiseLoc = required_param(&ok, dev, prog, "u_noiseTexture");
      backend.ssaoProjectionLoc =
          required_param(&ok, dev, prog, "u_projection");
      // CPU-supplied inverse: shaderc's spirv path (HLSL) has no
      // inverse() intrinsic, so both shader dialects take it as input.
      backend.ssaoInvProjectionLoc =
          required_param(&ok, dev, prog, "u_invProjection");
      backend.ssaoViewLoc = // u_viewMat, not u_view: bgfx reserves u_view as predefined.
      required_param(&ok, dev, prog, "u_viewMat");
      backend.ssaoNoiseScaleLoc =
          required_param(&ok, dev, prog, "u_noiseScale");
      backend.ssaoRadiusLoc = required_param(&ok, dev, prog, "u_radius");
      backend.ssaoBiasLoc = required_param(&ok, dev, prog, "u_bias");
      backend.ssaoSamplesParam = dev->shader_param(prog, "u_samples");
      if (!backend.ssaoSamplesParam.valid()) {
        ok = false;
      }
    } else {
      ok = false;
    }
  }
  if (backend.ssaoBlurShaderHandle != kInvalidShaderProgram) {
    backend.ssaoBlurProgram = shader_device_program(backend.ssaoBlurShaderHandle);
    const DeviceProgramHandle prog = backend.ssaoBlurProgram;
    if (prog != kInvalidDeviceProgram) {
      backend.ssaoBlurInputLoc =
          required_param(&ok, dev, prog, "u_ssaoInput");
      backend.ssaoBlurTexelSizeLoc =
          required_param(&ok, dev, prog, "u_texelSize");
    } else {
      ok = false;
    }
  }
  return ok;
}

// REQUIRED: uViewProjection — the only uniform; lines cannot project
// without it.
bool resolve_debug_line_program_state(BackendState &backend,
                                      const RenderDevice *dev) noexcept {
  backend.debugLineProgram = shader_device_program(backend.debugLineShaderHandle);
  const DeviceProgramHandle prog = backend.debugLineProgram;
  if (prog == kInvalidDeviceProgram) {
    return false;
  }
  bool ok = true;
  backend.debugLineViewProjectionLoc =
      required_param(&ok, dev, prog, "uViewProjection");
  return ok;
}

// REQUIRED: u_sceneColor for the log-luminance reduction, and every
// uniform of the adaptation pass that consumes it — without either program
// the chain would be rendered for nothing, so auto exposure stays off.
bool resolve_luminance_program_state(BackendState &backend,
                                     const RenderDevice *dev) noexcept {
  backend.luminanceProgram = shader_device_program(backend.luminanceShaderHandle);
  backend.exposureAdaptProgram =
      shader_device_program(backend.exposureAdaptShaderHandle);
  const DeviceProgramHandle prog = backend.luminanceProgram;
  const DeviceProgramHandle adapt = backend.exposureAdaptProgram;
  if ((prog == kInvalidDeviceProgram) || (adapt == kInvalidDeviceProgram)) {
    return false;
  }
  bool ok = true;
  backend.lumSceneColorLoc =
      required_param(&ok, dev, prog, "u_sceneColor");
  backend.adaptLuminanceLoc = required_param(&ok, dev, adapt, "u_luminance");
  backend.adaptPreviousLoc =
      required_param(&ok, dev, adapt, "u_previousExposure");
  backend.adaptParamsLoc = required_param(&ok, dev, adapt, "u_adapt");
  return ok;
}

// REQUIRED: the input sampler — the pass is a single fullscreen sample.
// On failure the cached program id is zeroed because the present draw
// gates on it rather than on an availability flag.
bool resolve_present_blit_program_state(BackendState &backend,
                                        const RenderDevice *dev) noexcept {
  backend.presentBlitProgram =
      shader_device_program(backend.presentBlitShaderHandle);
  const DeviceProgramHandle prog = backend.presentBlitProgram;
  if (prog == kInvalidDeviceProgram) {
    return false;
  }
  bool ok = true;
  backend.presentBlitInputLoc =
      required_param(&ok, dev, prog, "u_inputTexture");
  if (!ok) {
    backend.presentBlitProgram = kInvalidDeviceProgram;
  }
  return ok;
}

namespace {

void init_debug_line_pass(BackendState &backend,
                          const RenderDevice *dev) noexcept {
  const ShaderProgramHandle lineShader =
      load_configured_shader_program("debug_line.vert", "debug_line.frag");
  if (lineShader != kInvalidShaderProgram) {
    backend.debugLineShaderHandle = lineShader;
    if (resolve_debug_line_program_state(backend, dev)) {
      // Streamed position+color line vertices (7 floats per vertex).
      BufferDesc lineBufferDesc{};
      lineBufferDesc.usage = BufferUsage::Vertex;
      lineBufferDesc.access = BufferAccess::Stream;
      backend.debugLineVbo = dev->create_buffer(lineBufferDesc);
      if (backend.debugLineVbo != kInvalidDeviceBuffer) {
        GeometryDesc lineGeometryDesc{};
        lineGeometryDesc.vertexBuffer = backend.debugLineVbo;
        lineGeometryDesc.layout.strideBytes =
            static_cast<std::int32_t>(sizeof(float) * 7U);
        lineGeometryDesc.layout.attributeCount = 2U;
        lineGeometryDesc.layout.attributes[0] = {VertexSemantic::Position,
                                                 3, 0};
        lineGeometryDesc.layout.attributes[1] = {
            VertexSemantic::Color, 4,
            static_cast<std::int32_t>(sizeof(float) * 3U)};
        backend.debugLineGeometry = dev->create_geometry(lineGeometryDesc);
      }
      if (backend.debugLineGeometry != kInvalidDeviceGeometry) {
        backend.debugLineAvailable = true;
      } else if (backend.debugLineVbo != kInvalidDeviceBuffer) {
        dev->destroy_buffer(backend.debugLineVbo);
        backend.debugLineVbo = kInvalidDeviceBuffer;
      }
    } else {
      backend.debugLineShaderHandle = ShaderProgramHandle{};
      destroy_shader_program(lineShader);
    }
  } else {
    core::log_message(core::LogLevel::Warning, "renderer",
                      "debug line shader not available — overlays disabled");
  }
}

/// The passes with modules of their own: particles, temporal
/// anti-aliasing, velocity, depth of field and motion blur, each
/// soft-failing alone.
void init_post_passes(BackendState &backend,
                      const RenderDevice *dev) noexcept {
  init_particle_pass(backend.particles, dev);
  init_taa_pass(backend.taa, dev);
  init_velocity_pass(backend.velocity, dev);
  init_dof_pass(backend.dof, dev);
  init_motion_blur_pass(backend.motionBlur, dev);
}

/// Auto-exposure luminance and adaptation shaders and their cvars
/// (soft-fail: manual exposure). Off by default, so a scene looks the same
/// until its author opts in; r_exposure then compensates the adapted
/// exposure.
void init_auto_exposure(BackendState &backend,
                        const RenderDevice *dev) noexcept {
  core::cvar_register_bool("r_auto_exposure", false,
                           "Adapt exposure to the scene's average luminance");
  core::cvar_register_float("r_exposure", 1.0F,
                            "Exposure; with r_auto_exposure, the compensation "
                            "applied on top of the adapted exposure");
  core::cvar_register_float("r_auto_exposure_speed", 1.5F,
                            "Auto-exposure adaptation speed");
  core::cvar_register_float("r_auto_exposure_min", 0.1F,
                            "Minimum auto-exposure value");
  core::cvar_register_float("r_auto_exposure_max", 10.0F,
                            "Maximum auto-exposure value");
  {
    const ShaderProgramHandle lumShader = load_configured_shader_program(
        "fullscreen.vert", "luminance.frag");
    const ShaderProgramHandle adaptShader = load_configured_shader_program(
        "fullscreen.vert", "exposure_adapt.frag");
    backend.luminanceShaderHandle = lumShader;
    backend.exposureAdaptShaderHandle = adaptShader;
    if ((lumShader != kInvalidShaderProgram) &&
        (adaptShader != kInvalidShaderProgram) &&
        resolve_luminance_program_state(backend, dev)) {
      backend.autoExposureAvailable = true;
    } else {
      if (lumShader != kInvalidShaderProgram) {
        destroy_shader_program(lumShader);
      }
      if (adaptShader != kInvalidShaderProgram) {
        destroy_shader_program(adaptShader);
      }
      backend.luminanceShaderHandle = ShaderProgramHandle{};
      backend.exposureAdaptShaderHandle = ShaderProgramHandle{};
      core::log_message(core::LogLevel::Warning, "renderer",
                        "luminance or exposure adaptation shader not "
                        "available — auto-exposure disabled");
    }
  }
}

} // namespace

void init_backend_post(BackendState &backend,
                       const RenderDevice *dev) noexcept {
  // FXAA shader (soft-fail: AA simply disabled if shader unavailable).
  core::cvar_register_bool("r_fxaa", true, "Enable FXAA anti-aliasing");
  const ShaderProgramHandle fxaaShader = load_configured_shader_program(
      "fullscreen.vert", "fxaa.frag");
  if (fxaaShader != kInvalidShaderProgram) {
    backend.fxaaShaderHandle = fxaaShader;
    if (!resolve_fxaa_program_state(backend, dev)) {
      backend.fxaaShaderHandle = ShaderProgramHandle{};
      destroy_shader_program(fxaaShader);
    }
  } else {
    core::log_message(core::LogLevel::Warning, "renderer",
                      "FXAA shader not available — anti-aliasing disabled");
  }

  // Present blit (soft-fail: only player mode draws it; the editor
  // overlay presents the scene otherwise).
  {
    const ShaderProgramHandle presentShader = load_configured_shader_program(
        "fullscreen.vert", "present_blit.frag");
    if (presentShader != kInvalidShaderProgram) {
      backend.presentBlitShaderHandle = presentShader;
      if (!resolve_present_blit_program_state(backend, dev)) {
        backend.presentBlitShaderHandle = ShaderProgramHandle{};
        destroy_shader_program(presentShader);
      }
    } else {
      core::log_message(core::LogLevel::Warning, "renderer",
                        "present blit shader not available — player-mode "
                        "backbuffer present disabled");
    }
  }

  // Bloom shaders (soft-fail: bloom simply disabled if shaders unavailable).
  core::cvar_register_bool("r_bloom", true, "Enable bloom");
  core::cvar_register_float("r_bloom_threshold", 1.0F,
                            "Bloom brightness threshold");
  core::cvar_register_float("r_bloom_intensity", 0.3F, "Bloom intensity");
  {
    const ShaderProgramHandle threshShader =
        load_configured_shader_program("fullscreen.vert",
                            "bloom_threshold.frag");
    if (threshShader != kInvalidShaderProgram) {
      backend.bloomThresholdShaderHandle = threshShader;
    }

    const ShaderProgramHandle downShader =
        load_configured_shader_program("fullscreen.vert",
                            "bloom_downsample.frag");
    if (downShader != kInvalidShaderProgram) {
      backend.bloomDownsampleShaderHandle = downShader;
    }

    const ShaderProgramHandle upShader = load_configured_shader_program(
        "fullscreen.vert", "bloom_upsample.frag");
    if (upShader != kInvalidShaderProgram) {
      backend.bloomUpsampleShaderHandle = upShader;
    }

    static_cast<void>(resolve_bloom_program_state(backend, dev));

    if (backend.bloomThresholdProgram == kInvalidDeviceProgram ||
        backend.bloomDownsampleProgram == kInvalidDeviceProgram ||
        backend.bloomUpsampleProgram == kInvalidDeviceProgram) {
      core::log_message(core::LogLevel::Warning, "renderer",
                        "bloom shaders not fully available — bloom disabled");
    }
  }

  // SSAO shaders (soft-fail: SSAO simply disabled if shaders unavailable).
  core::cvar_register_bool("r_ssao", true, "Enable SSAO");
  core::cvar_register_float("r_ssao_radius", 0.5F, "SSAO sample radius");
  core::cvar_register_float("r_ssao_bias", 0.025F, "SSAO depth bias");
  {
    const ShaderProgramHandle ssaoShader = load_configured_shader_program(
        "fullscreen.vert", "ssao.frag");
    if (ssaoShader != kInvalidShaderProgram) {
      backend.ssaoShaderHandle = ssaoShader;
    }

    const ShaderProgramHandle ssaoBlurShader = load_configured_shader_program(
        "fullscreen.vert", "ssao_blur.frag");
    if (ssaoBlurShader != kInvalidShaderProgram) {
      backend.ssaoBlurShaderHandle = ssaoBlurShader;
    }

    const bool ssaoUniformsOk = resolve_ssao_program_state(backend, dev);

    if (ssaoUniformsOk && backend.ssaoProgram != kInvalidDeviceProgram &&
        backend.ssaoBlurProgram != kInvalidDeviceProgram) {
      backend.ssaoAvailable = true;
      generate_ssao_kernel(backend.ssaoKernel, 32);
      backend.ssaoNoiseTexture = create_ssao_noise_texture();
      if (backend.ssaoNoiseTexture == kInvalidDeviceTexture) {
        core::log_message(core::LogLevel::Warning, "renderer",
                          "SSAO noise texture creation failed — SSAO disabled");
        backend.ssaoAvailable = false;
      }
    } else {
      core::log_message(core::LogLevel::Warning, "renderer",
                        "SSAO shaders not fully available — SSAO disabled");
    }
  }

  // Depth-tested debug line pass (soft-fail: debug overlays simply skipped).
  init_debug_line_pass(backend, dev);

  init_auto_exposure(backend, dev);

  init_post_passes(backend, dev);
  initialize_post_process_stack();

  static_cast<void>(initialize_gpu_profiler());
}

void release_post_passes(BackendState &backend,
                         const RenderDevice *dev) noexcept {
  release_particle_pass(backend.particles, dev);
  release_taa_pass(backend.taa);
  release_velocity_pass(backend.velocity);
  release_dof_pass(backend.dof);
  release_motion_blur_pass(backend.motionBlur);
}

void release_view_post_targets(RenderViewResources &view,
                               const RenderDevice *dev) noexcept {
  release_taa_history(view.taa, dev);
  release_velocity_target(view.velocity, dev);
  release_dof_targets(view.dof, dev);
  release_motion_blur_targets(view.motionBlur, dev);
}

} // namespace engine::renderer
