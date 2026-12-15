// Implements GPU instance culling declared in instance_cull.h.

#include "instance_cull.h"

#include "command_buffer_init_internal.h"

#include "engine/core/logging.h"

namespace engine::renderer {

bool resolve_instance_cull(InstanceCullProgram &cull,
                           const RenderDevice *dev) noexcept {
  cull.available = false;
  cull.program = shader_device_program(cull.shader);
  if ((cull.program == kInvalidDeviceProgram) || !dev->caps.drawIndirect) {
    return false;
  }
  bool ok = true;
  cull.planes = required_param(&ok, dev, cull.program, "u_cullPlanes");
  cull.center = required_param(&ok, dev, cull.program, "u_cullCenter");
  cull.extents = required_param(&ok, dev, cull.program, "u_cullExtents");
  cull.draw = required_param(&ok, dev, cull.program, "u_cullDraw");
  cull.available = ok;
  return ok;
}

bool init_instance_cull(InstanceCullProgram &cull,
                        const RenderDevice *dev) noexcept {
  if (dev->caps.drawIndirect) {
    cull.shader = load_configured_compute_program("instance_cull.comp");
  }
  if (!resolve_instance_cull(cull, dev)) {
    core::log_message(core::LogLevel::Warning, "renderer",
                      "instance culling: no indirect draws or its program "
                      "is unavailable; GPU instance sets are not drawn");
  }
  return cull.available;
}

void release_instance_cull(InstanceCullProgram &cull,
                           const RenderDevice *) noexcept {
  if (cull.shader != kInvalidShaderProgram) {
    destroy_shader_program(cull.shader);
  }
  cull = InstanceCullProgram{};
}

} // namespace engine::renderer
