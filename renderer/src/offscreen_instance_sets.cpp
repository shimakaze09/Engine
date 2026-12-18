// Implements the offscreen views' instance-set culls and draws declared in
// offscreen_instance_sets.h on the instance-set pass's storage and the
// forward instance-list program.

#include "offscreen_instance_sets.h"

#include <limits>

#include "command_buffer_context.h"
#include "command_buffer_flush_internal.h"
#include "forward_programs_state.h"
#include "instance_set_pass.h"
#include "mesh_draw.h"

#include "engine/math/frustum.h"
#include "engine/renderer/command_buffer.h"
#include "engine/renderer/mesh_loader.h"
#include "engine/renderer/render_device.h"

namespace engine::renderer {

std::uint32_t
record_capture_instance_sets(FrameFlushContext &ctx,
                             const InstanceSetResources *sets,
                             std::uint32_t capture, std::uint32_t layers,
                             const math::Mat4 &viewProjection) noexcept {
  const std::uint32_t view =
      kInstanceSetCaptureView + static_cast<std::uint32_t>(capture);
  if ((sets == nullptr) || (capture >= kMaxSceneCaptures)) {
    return 0U;
  }
  return record_instance_set_offscreen_view(
             ctx, *sets, view, layers,
             math::frustum_from_view_projection(viewProjection,
                                                ctx.dev->caps.depthZeroToOne))
             ? view
             : 0U;
}

void draw_offscreen_instance_sets(const OffscreenSceneInputs &inputs,
                                  const OffscreenCamera &camera,
                                  const ForwardDrawProgram &program,
                                  DeviceProgramHandle restore) noexcept {
  if ((camera.setView == 0U) || (inputs.sets == nullptr) ||
      (inputs.setList == nullptr)) {
    return;
  }
  const RenderDevice *dev = inputs.dev;
  const ForwardPrograms &programs = *inputs.programs;
  // A mesh showing the target being rendered is drawn without it.
  ForwardDrawBindings bindings{};
  bindings.passTarget = camera.renderTarget;
  bindings.lights = inputs.lights;
  // A set spans the scene; every light that reaches the camera may light
  // it.
  ForwardDrawReach reach{};
  reach.center = camera.position;
  reach.radius = std::numeric_limits<float>::max();
  for (std::size_t i = 0U; i < inputs.setList->count; ++i) {
    InstanceCullDraw draw{};
    const InstanceSetDraw &set = inputs.setList->sets[i];
    const GpuMesh *mesh = lookup_gpu_mesh(inputs.registry, set.mesh);
    if (!instance_set_shadow_draw(*inputs.sets, camera.setView, i, &draw) ||
        (mesh == nullptr) || (mesh->geometry == kInvalidDeviceGeometry)) {
      continue;
    }
    DrawCommand command{};
    command.mesh = set.mesh;
    command.material = set.material;
    command.layers = set.layers;
    command.receiveShadows = set.receiveShadows;
    dev->bind_program(programs.program);
    reach.layers = set.layers;
    select_forward_draw_lights(program, *inputs.backend, dev, reach, &bindings);
    upload_forward_material(program, *inputs.backend, dev, command, &bindings);
    upload_mesh_streams(dev, programs.meshStreams, *mesh);
    dev->bind_program(programs.listProgram);
    draw_listed_instances(dev, mesh->geometry, draw, programs.listParam,
                          kForwardListedUnits);
    if (inputs.frameStats != nullptr) {
      ++inputs.frameStats->drawCalls;
      ++inputs.frameStats->instanceSetDraws;
    }
  }
  dev->bind_program(restore);
}

} // namespace engine::renderer
