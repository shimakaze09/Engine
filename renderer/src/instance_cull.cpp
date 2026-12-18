// Loads, re-resolves and releases the GPU instance culling programs
// declared in instance_cull.h.

#include "instance_cull.h"

#include "command_buffer_init_internal.h"

#include "engine/core/logging.h"

namespace engine::renderer {

namespace {

PyramidParams pyramid_params(bool *ok, const RenderDevice *dev,
                             DeviceProgramHandle program) noexcept {
  PyramidParams params{};
  params.pyramid = required_param(ok, dev, program, "s_depthPyramid");
  params.viewProjection = required_param(ok, dev, program, "u_cullViewProj");
  params.depth = required_param(ok, dev, program, "u_cullDepth");
  params.clip = required_param(ok, dev, program, "u_cullClip");
  return params;
}

/// Resolves the occlusion programs' parameters; their availability.
bool resolve_occlusion(InstanceOcclusionProgram &occlusion,
                       const RenderDevice *dev) noexcept {
  occlusion.available = false;
  occlusion.program = shader_device_program(occlusion.shader);
  occlusion.revealProgram = shader_device_program(occlusion.revealShader);
  if ((occlusion.program == kInvalidDeviceProgram) ||
      (occlusion.revealProgram == kInvalidDeviceProgram)) {
    return false;
  }
  bool ok = true;
  const DeviceProgramHandle program = occlusion.program;
  occlusion.planes = required_param(&ok, dev, program, "u_cullPlanes");
  occlusion.center = required_param(&ok, dev, program, "u_cullCenter");
  occlusion.extents = required_param(&ok, dev, program, "u_cullExtents");
  occlusion.draw = required_param(&ok, dev, program, "u_cullDraw");
  occlusion.list = required_param(&ok, dev, program, "u_instanceList");
  occlusion.occludedList = required_param(&ok, dev, program, "u_occludedList");
  occlusion.pyramid = pyramid_params(&ok, dev, program);
  const DeviceProgramHandle reveal = occlusion.revealProgram;
  occlusion.revealCenter = required_param(&ok, dev, reveal, "u_cullCenter");
  occlusion.revealExtents = required_param(&ok, dev, reveal, "u_cullExtents");
  occlusion.revealList = required_param(&ok, dev, reveal, "u_instanceList");
  occlusion.revealOccludedList =
      required_param(&ok, dev, reveal, "u_occludedList");
  occlusion.revealPyramid = pyramid_params(&ok, dev, reveal);
  occlusion.available = ok;
  return ok;
}

} // namespace

bool resolve_instance_cull(InstanceCullProgram &cull,
                           const RenderDevice *dev) noexcept {
  cull.available = false;
  static_cast<void>(resolve_occlusion(cull.occlusion, dev));
  cull.program = shader_device_program(cull.shader);
  cull.argsProgram = shader_device_program(cull.argsShader);
  cull.clearProgram = shader_device_program(cull.clearShader);
  if ((cull.program == kInvalidDeviceProgram) ||
      (cull.argsProgram == kInvalidDeviceProgram) ||
      (cull.clearProgram == kInvalidDeviceProgram) || !dev->caps.drawIndirect) {
    return false;
  }
  bool ok = true;
  cull.planes = required_param(&ok, dev, cull.program, "u_cullPlanes");
  cull.center = required_param(&ok, dev, cull.program, "u_cullCenter");
  cull.extents = required_param(&ok, dev, cull.program, "u_cullExtents");
  cull.draw = required_param(&ok, dev, cull.program, "u_cullDraw");
  cull.list = required_param(&ok, dev, cull.program, "u_instanceList");
  cull.argsDraw = required_param(&ok, dev, cull.argsProgram, "u_cullDraw");
  cull.argsList = required_param(&ok, dev, cull.argsProgram, "u_instanceList");
  cull.clearList =
      required_param(&ok, dev, cull.clearProgram, "u_instanceList");
  cull.available = ok;
  return ok;
}

bool init_instance_cull(InstanceCullProgram &cull,
                        const RenderDevice *dev) noexcept {
  if (dev->caps.drawIndirect) {
    cull.shader = load_configured_compute_program("instance_cull.comp");
    cull.argsShader =
        load_configured_compute_program("instance_list_args.comp");
    cull.clearShader =
        load_configured_compute_program("instance_list_clear.comp");
    cull.occlusion.shader =
        load_configured_compute_program("instance_cull_occlusion.comp");
    cull.occlusion.revealShader =
        load_configured_compute_program("instance_reveal.comp");
  }
  if (!resolve_instance_cull(cull, dev)) {
    core::log_message(core::LogLevel::Warning, "renderer",
                      "instance culling: no indirect draws or its programs "
                      "are unavailable; GPU instance sets are not drawn");
  } else if (!cull.occlusion.available) {
    core::log_message(core::LogLevel::Warning, "renderer",
                      "instance culling: the occlusion programs are "
                      "unavailable; instance sets cull by frustum only");
  }
  return cull.available;
}

void release_instance_cull(InstanceCullProgram &cull,
                           const RenderDevice *) noexcept {
  for (const ShaderProgramHandle shader :
       {cull.shader, cull.argsShader, cull.clearShader, cull.occlusion.shader,
        cull.occlusion.revealShader}) {
    if (shader != kInvalidShaderProgram) {
      destroy_shader_program(shader);
    }
  }
  cull = InstanceCullProgram{};
}

} // namespace engine::renderer
