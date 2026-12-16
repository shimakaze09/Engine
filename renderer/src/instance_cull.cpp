// Loads, re-resolves and releases the GPU instance culling programs
// declared in instance_cull.h.

#include "instance_cull.h"

#include "command_buffer_init_internal.h"

#include "engine/core/logging.h"

namespace engine::renderer {

bool resolve_instance_cull(InstanceCullProgram &cull,
                           const RenderDevice *dev) noexcept {
  cull.available = false;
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
  }
  if (!resolve_instance_cull(cull, dev)) {
    core::log_message(core::LogLevel::Warning, "renderer",
                      "instance culling: no indirect draws or its programs "
                      "are unavailable; GPU instance sets are not drawn");
  }
  return cull.available;
}

void release_instance_cull(InstanceCullProgram &cull,
                           const RenderDevice *) noexcept {
  for (const ShaderProgramHandle shader :
       {cull.shader, cull.argsShader, cull.clearShader}) {
    if (shader != kInvalidShaderProgram) {
      destroy_shader_program(shader);
    }
  }
  cull = InstanceCullProgram{};
}

} // namespace engine::renderer
