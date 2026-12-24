// Implements the post passes' cvars: the FXAA, bloom, SSAO, temporal AA
// and auto exposure cvars their passes and the tonemap read, and the
// release of the passes the frame pass set owns.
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
#include "engine/renderer/render_device.h"
#include "engine/renderer/shader_system.h"
#include "engine/renderer/shadow_map.h"
#include "engine/renderer/texture_loader.h"
#include "command_buffer_init_internal.h"

namespace engine::renderer {

namespace {

/// r_taa, which the temporal AA pass (taa_pass.h) and the frame setup's
/// jitter (engine_view_jitter) read.
void register_taa_cvar() noexcept {
  core::cvar_register_bool("r_taa", false,
                           "Temporal anti-aliasing (replaces FXAA while on)");
}

/// The auto exposure cvars, which the auto exposure pass
/// (auto_exposure_pass.h) and the tonemap read. Off by default, so a scene
/// looks the same until its author opts in; r_exposure then compensates
/// the adapted exposure.
void register_auto_exposure_cvars() noexcept {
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
}

} // namespace

void register_post_cvars() noexcept {
  // The FXAA pass (fxaa_pass.h) reads it.
  core::cvar_register_bool("r_fxaa", true, "Enable FXAA anti-aliasing");

  // The bloom pass (bloom_pass.h) reads the first two; the tonemap
  // composites its chain by the third.
  core::cvar_register_bool("r_bloom", true, "Enable bloom");
  core::cvar_register_float("r_bloom_threshold", 1.0F,
                            "Bloom brightness threshold");
  core::cvar_register_float("r_bloom_intensity", 0.3F, "Bloom intensity");

  // The SSAO pass (ssao_pass.h) reads the first three, the deferred
  // lighting the last.
  core::cvar_register_bool("r_ssao", true, "Enable SSAO");
  core::cvar_register_float("r_ssao_radius", 0.5F, "SSAO sample radius");
  core::cvar_register_float("r_ssao_bias", 0.025F, "SSAO depth bias");
  core::cvar_register_float("r_ssao_direct", 0.5F,
                            "Share of SSAO that also darkens direct light, 0 "
                            "to 1");

  register_auto_exposure_cvars();

  register_taa_cvar();

  static_cast<void>(initialize_gpu_profiler());
}

void release_post_passes(BackendState &backend,
                         const RenderDevice *dev) noexcept {
  release_frame_pass_set(backend.framePasses, dev);
}

} // namespace engine::renderer
