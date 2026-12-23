// Implements the soft-fail lighting initialization: the deferred path's
// and the fog's cvars, the depth-seed program, and the cascade, spot and
// point shadow maps with their cvars.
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

namespace engine::renderer {

bool device_runs_deferred(const RenderDevice *dev) noexcept {
  return (dev != nullptr) && (dev->caps.maxTextureSamplers >=
                              static_cast<std::uint16_t>(kIblBrdfLutUnit + 1));
}

namespace {

/// Creates the cascade, spot and point maps, each soft: a map that fails
/// is logged and leaves its family off.
void init_shadow_maps(BackendState &backend) noexcept {
  if (!initialize_shadow_maps(backend.shadowState)) {
    core::log_message(core::LogLevel::Warning, "renderer",
                      "shadow map FBO creation failed — shadows disabled");
  }
  if (!initialize_spot_shadow_maps(backend.spotShadowState)) {
    core::log_message(
        core::LogLevel::Warning, "renderer",
        "spot shadow FBO creation failed — spot shadows disabled");
  }
  if (!initialize_point_shadow_maps(backend.pointShadowState)) {
    core::log_message(core::LogLevel::Warning, "renderer",
                      "point shadow cubemap creation failed — disabled");
  }
}

/// The fog cvars: r_fog_source, which picks where a view's fog comes
/// from, and the r_fog_* and r_height_fog_* settings it can stand in.
void register_fog_cvars() noexcept {
  core::cvar_register_string(
      "r_fog_source", "scene",
      "Fog source: scene (the scene's Fog component), cvars (the r_fog_* "
      "and r_height_fog_* settings, a debug override), off");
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
  // A debug override under r_fog_source "cvars": a scene's fog is its
  // Fog component (scene_fog.h).
  core::cvar_register_bool("r_height_fog", false, "Enable height fog");
  core::cvar_register_float("r_height_fog_base", 0.0F,
                            "Height fog base world Y");
  core::cvar_register_float("r_height_fog_density", 0.015F,
                            "Height fog density at base height");
  core::cvar_register_float("r_height_fog_falloff", 0.08F,
                            "Height fog exponential falloff above base");
  core::cvar_register_int("r_height_fog_steps", 8,
                          "Height fog ray-march step count");
}

} // namespace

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
  register_fog_cvars();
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
  } else {
    // The deferred path's depth-seed pass (seed_scene_depth). Soft-fail:
    // without it the path draws no sky, and its forward and transparent
    // draws test against a depth its opaque surfaces are not in.
    const ShaderProgramHandle depthCopy =
        load_configured_shader_program("fullscreen.vert", "depth_copy.frag");
    if (depthCopy != kInvalidShaderProgram) {
      backend.depthCopyShaderHandle = depthCopy;
      backend.depthCopyProgram = shader_device_program(depthCopy);
      backend.depthCopyDepthLoc =
          dev->shader_param(backend.depthCopyProgram, "uDepth");
    } else {
      core::log_message(core::LogLevel::Warning, "renderer",
                        "depth-seed program unavailable — the deferred path "
                        "draws no sky, and no surface hides what it draws "
                        "after its lighting");
    }
  }

  // The shadow maps. Their programs are the shadows row's
  // (shadow_programs.h), and a family draws only while both are there.
  core::cvar_register_bool("r_shadows", true, "Enable cascaded shadow maps");
  core::cvar_register_float("r_shadow_lambda", 0.75F,
                            "CSM cascade split blend (0=uniform, 1=log)");
  core::cvar_register_bool("r_shadow_cache", true,
                           "Reuse directional shadow maps when unchanged");
  core::cvar_register_bool(
      "r_shadow_debug", false,
      "Log when shadow casters are dropped due to slot limits");
  core::cvar_register_bool("r_spot_shadows", true,
                           "Enable spot light shadow maps");
  core::cvar_register_bool("r_point_shadows", true,
                           "Enable point light cubemap shadow maps");
  init_shadow_maps(backend);
}

} // namespace engine::renderer
