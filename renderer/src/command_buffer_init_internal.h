// Declares the backend initialization stages command_buffer.cpp sequences:
// the hard-fail core (device, shader system, cooked shaders), then the
// soft-fail environment, lighting, and post/overlay groups whose
// availability flags gate their passes.

#pragma once

#include "engine/core/logging.h"
#include "engine/renderer/shader_system.h"
#include "command_buffer_context.h"

#include <cstdio>

namespace engine::renderer {

/// Loads a shader pair from the configured shader root.
ShaderProgramHandle load_configured_shader_program(
    const char *vertFileName, const char *fragFileName) noexcept;

/// Loads a compute program from the configured shader root.
ShaderProgramHandle
load_configured_compute_program(const char *computeFileName) noexcept;

/// Loads a shader-pair variant from the configured shader root with the
/// given preprocessor defines.
ShaderProgramHandle load_configured_shader_variant(
    const char *vertFileName, const char *fragFileName,
    const ShaderDefine *defines, std::size_t defineCount) noexcept;

/// Loads a variant pairing the configured root's `vertFileName` with the
/// fragment stage at the VFS path `fragPath` -- an authored surface's,
/// which cooks beside the surface rather than under the root.
ShaderProgramHandle
load_configured_vertex_variant(const char *vertFileName, const char *fragPath,
                               const ShaderDefine *defines,
                               std::size_t defineCount) noexcept;

/// Whether the configured shader root's `fileName` is cooked for the open
/// device (shader_is_cooked).
bool configured_shader_is_cooked(const char *fileName) noexcept;

/// Hard-fail core: render device, shader system, the engine's shaders being
/// cooked at all, and the fullscreen attribute-less geometry. On any failure
/// the partial state is unwound and the backend is marked failed.
bool init_backend_core(BackendState &backend) noexcept;

/// Whether `dev` can run the deferred path's programs: the deferred
/// lighting's sampler units top out at kIblBrdfLutUnit, so 16-unit devices
/// (WebGL2's floor) pass. Checked before any deferred program is created,
/// because creating one a device cannot run is not survivable everywhere
/// (WebGL2's render-target limits fail at compile, fatal under bgfx).
/// False for no device. Cannot fail.
bool device_runs_deferred(const RenderDevice *dev) noexcept;

/// Why scene rendering is unavailable when the engine's `what` shader
/// program did not load, written into `out`: nearly always a missing or
/// incomplete cook, so it names the folder the cooked binaries were read
/// from and the targets that write it. Called while the device is still
/// open, for its cooked-program profile.
void describe_shader_failure(const char *what, char *out,
                             std::size_t capacity) noexcept;

/// Soft-fail sky and IBL programs: cubemap skybox, Preetham, procedural
/// scatter, environment prefilter/irradiance, and the BRDF LUT.
void init_backend_environment(BackendState &backend,
                              const RenderDevice *dev) noexcept;

/// Soft-fail deferred pipeline (cvars, G-Buffer/lighting/debug programs and
/// uniforms) plus the cascade/spot/point shadow depth programs.
void init_backend_lighting(BackendState &backend,
                           const RenderDevice *dev) noexcept;

/// Registers the cvars the post passes read. The passes' own programs,
/// the debug overlay's and the present's included, are the frame pass
/// set's (frame_pass.h). Cannot fail.
void register_post_cvars() noexcept;

/// Releases the state the frame pass set's passes own, and their state
/// for every view.
void release_post_passes(BackendState &backend,
                         const RenderDevice *dev) noexcept;

// Per-program resolvers shared by initialization and hot-reload refresh:
// each re-reads the device program from its stored handle
// and re-queries every cached shader param (and uniform-block binding
// where the program uses one). Every queried name is classified REQUIRED
// (looked up through required_param; the pass cannot render meaningfully
// without it) or OPTIONAL (safe shader default or conditionally used;
// plain shader_param). A resolver returns false when any REQUIRED param
// is invalid or a required block is absent, so init leaves the family
// unavailable and refresh downgrades it.

/// Looks up a REQUIRED shader parameter: returns the param and clears *ok
/// when the current link no longer exposes it, so resolvers accumulate one
/// verdict instead of silently caching an invalid param.
inline ShaderParam required_param(bool *ok, const RenderDevice *dev,
                                  DeviceProgramHandle program,
                                  const char *name) noexcept {
  const ShaderParam param = dev->shader_param(program, name);
  if (!param.valid()) {
    // Naming the missing uniform turns "shaders missing required
    // uniforms" from a dead end into a direct pointer at the shader or
    // introspection gap responsible.
    char msg[112] = {};
    std::snprintf(msg, sizeof(msg), "required shader uniform missing: %s",
                  name);
    core::log_message(core::LogLevel::Info, "renderer", msg);
    *ok = false;
  }
  return param;
}

/// Recomputes one family's availability from this reload's reflection
/// result and its (reload-invariant) resource readiness, logging only on
/// transitions so a broken edit warns once and a corrected reload
/// restores the feature.
inline void recompute_availability(bool *availability, bool reflectionOk,
                                   bool resourcesReady,
                                   const char *familyName) noexcept {
  const bool nowAvailable = reflectionOk && resourcesReady;
  if (*availability && !nowAvailable) {
    char message[128] = {};
    std::snprintf(message, sizeof(message),
                  "%s lost required state on shader reload — disabled",
                  familyName);
    core::log_message(core::LogLevel::Warning, "renderer", message);
  } else if (!*availability && nowAvailable) {
    char message[128] = {};
    std::snprintf(message, sizeof(message),
                  "%s restored by shader reload — re-enabled", familyName);
    core::log_message(core::LogLevel::Info, "renderer", message);
  }
  *availability = nowAvailable;
}

/// Cubemap skybox program.
bool resolve_skybox_program_state(BackendState &backend,
                                  const RenderDevice *dev) noexcept;

/// Preetham procedural sky program.
bool resolve_preetham_sky_program_state(BackendState &backend,
                                        const RenderDevice *dev) noexcept;

/// Hosek-Wilkie procedural scatter sky program.
bool resolve_hosek_sky_program_state(BackendState &backend,
                                     const RenderDevice *dev) noexcept;

/// Specular environment prefilter program.
bool resolve_environment_prefilter_program_state(
    BackendState &backend, const RenderDevice *dev) noexcept;

/// Diffuse irradiance convolution program.
bool resolve_environment_irradiance_program_state(
    BackendState &backend, const RenderDevice *dev) noexcept;

/// Split-sum BRDF LUT program: id only, no cached uniforms.
bool resolve_environment_brdf_lut_program_state(
    BackendState &backend, const RenderDevice *dev) noexcept;

/// Re-resolves every cached device program, shader param, and uniform-
/// block binding from the shader-system handles after a hot reload, and
/// downgrades availability flags whose program lost a required param.
/// Called by flush_renderer when shader_reload_epoch() moves past
/// BackendState::programCacheEpoch.
void refresh_backend_program_state(BackendState &backend,
                                   const RenderDevice *dev) noexcept;

} // namespace engine::renderer
