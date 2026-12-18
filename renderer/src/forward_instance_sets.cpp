// Implements the forward path's instance-set draws declared in
// forward_instance_sets.h on the camera's culls (instance_set_pass.h) and
// the forward instance-list program.

#include "forward_instance_sets.h"

#include <limits>

#include "command_buffer_context.h"
#include "command_buffer_flush_internal.h"
#include "forward_draws.h"
#include "forward_programs.h"
#include "forward_programs_state.h"
#include "instance_cull.h"
#include "instance_set_pass.h"
#include "mesh_draw.h"

#include "engine/renderer/command_buffer.h"
#include "engine/renderer/mesh_loader.h"
#include "engine/renderer/render_device.h"

namespace engine::renderer {

namespace {

/// Binds the list program with the units the physically-based run's
/// samplers sit at, since a newly bound program's samplers start at their
/// defaults (bind_run_program).
void bind_list_program(const FrameFlushContext &ctx,
                       const ForwardPrograms &programs) noexcept {
  ctx.dev->bind_program(programs.listProgram);
  apply_pbr_ibl_uniforms(programs, ctx.backend, ctx.dev, ctx.ibl);
  if (programs.albedoMapLocation.valid()) {
    ctx.dev->set_param_i32(programs.albedoMapLocation, 0);
  }
}

} // namespace

void draw_forward_instance_sets(FrameFlushContext &ctx, ForwardDraws &draws,
                                bool revealed) noexcept {
  const InstanceSetResources *sets = engine_instance_sets(ctx.backend);
  const InstanceSetList *list =
      (ctx.viewDesc != nullptr) ? ctx.viewDesc->instanceSets : nullptr;
  const ForwardPrograms &programs = *draws.programs;
  if (ctx.deferred || (sets == nullptr) || (sets->storage == nullptr) ||
      (programs.listProgram == kInvalidDeviceProgram) ||
      !instance_set_list_draws(list)) {
    return;
  }
  const RenderDevice *dev = ctx.dev;
  const InstanceSetStorage &storage = *sets->storage;
  ForwardDrawBindings bindings{};
  bindings.lights = &ctx.lights;
  // A set spans the scene; every light that reaches the camera may light
  // it.
  ForwardDrawReach reach{};
  reach.center = (ctx.viewDesc != nullptr) ? ctx.viewDesc->camera.position
                                           : math::Vec3(0.0F, 0.0F, 0.0F);
  reach.radius = std::numeric_limits<float>::max();
  for (std::size_t i = 0U; (i < storage.viewCount) && (i < list->count); ++i) {
    const InstanceCullDraw &culled =
        revealed ? storage.revealDraws[i] : storage.viewDraws[i];
    const InstanceSetDraw &set = list->sets[i];
    const GpuMesh *mesh = lookup_gpu_mesh(ctx.registry, set.mesh);
    if ((culled.instanceCount == 0U) || (mesh == nullptr) ||
        (mesh->geometry == kInvalidDeviceGeometry)) {
      continue;
    }
    DrawCommand command{};
    command.mesh = set.mesh;
    command.material = set.material;
    command.layers = set.layers;
    command.receiveShadows = set.receiveShadows;
    dev->bind_program(programs.program);
    reach.layers = set.layers;
    select_forward_draw_lights(draws.program, ctx.backend, dev, reach,
                               &bindings);
    upload_forward_material(draws.program, ctx.backend, dev, command,
                            &bindings);
    upload_mesh_streams(dev, programs.meshStreams, *mesh);
    bind_list_program(ctx, programs);
    draw_listed_instances(dev, mesh->geometry, culled, programs.listParam,
                          kForwardListedUnits);
    ++ctx.frameStats.drawCalls;
    ++(revealed ? ctx.frameStats.instanceSetRevealDraws
                : ctx.frameStats.instanceSetDraws);
  }
  dev->bind_program(draws.bound);
}

} // namespace engine::renderer
