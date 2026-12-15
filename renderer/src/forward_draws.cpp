// Implements the forward draws a view's passes share (forward_draws.h):
// the physically-based program bound with the view's uniforms, each run of
// a range drawn with its shading model's program, and the opaque range's
// static batches drawn instanced where the program can.

#include "forward_draws.h"

#include "command_buffer_context.h"
#include "mesh_draw.h"

#include "engine/math/mat4.h"
#include "engine/math/transform.h"
#include "engine/renderer/camera.h"
#include "engine/renderer/mesh_loader.h"
#include "engine/renderer/render_device.h"

#include <algorithm>
#include <cstddef>
#include <cstdint>

namespace engine::renderer {

namespace {

/// A sphere around every instance of `batch`: the box around each
/// instance's bounding sphere, then the sphere around that box.
void batch_light_bounds(const CommandBufferView &view,
                        const StaticMeshBatch &batch, const GpuMesh &mesh,
                        math::Vec3 *outCenter, float *outRadius) noexcept {
  math::Vec3 lo{};
  math::Vec3 hi{};
  for (std::uint32_t local = 0U; local < batch.count; ++local) {
    math::Vec3 center{};
    float radius = 0.0F;
    forward_draw_bounds(view.data[batch.first + local], mesh, &center, &radius);
    const math::Vec3 instanceLo(center.x - radius, center.y - radius,
                                center.z - radius);
    const math::Vec3 instanceHi(center.x + radius, center.y + radius,
                                center.z + radius);
    if (local == 0U) {
      lo = instanceLo;
      hi = instanceHi;
      continue;
    }
    lo = math::Vec3(std::min(lo.x, instanceLo.x), std::min(lo.y, instanceLo.y),
                    std::min(lo.z, instanceLo.z));
    hi = math::Vec3(std::max(hi.x, instanceHi.x), std::max(hi.y, instanceHi.y),
                    std::max(hi.z, instanceHi.z));
  }
  *outCenter = math::mul(math::add(lo, hi), 0.5F);
  *outRadius = math::length(math::sub(hi, lo)) * 0.5F;
}

/// The mesh `command` draws, or null when it has nothing to draw.
const GpuMesh *drawable_mesh(const FrameFlushContext &ctx,
                             const DrawCommand &command) noexcept {
  const GpuMesh *mesh = lookup_gpu_mesh(ctx.registry, command.mesh);
  return ((mesh != nullptr) && (mesh->geometry != kInvalidDeviceGeometry) &&
          (mesh->vertexCount != 0U))
             ? mesh
             : nullptr;
}

/// Binds `program` for a run unless it is bound. Parameter values are
/// registry-global by name and carry across a bind, but a sampler uniform
/// left at its default unit aliases whatever sits there, so each newly
/// bound program gets its units.
void bind_run_program(const FrameFlushContext &ctx, ForwardDraws &draws,
                      DeviceProgramHandle program) noexcept {
  if (program == draws.bound) {
    return;
  }
  const ForwardPrograms &programs = *draws.programs;
  ctx.dev->bind_program(program);
  draws.bound = program;
  apply_pbr_ibl_uniforms(programs, ctx.backend, ctx.dev, ctx.ibl);
  if (programs.albedoMapLocation.valid()) {
    ctx.dev->set_param_i32(programs.albedoMapLocation, 0);
  }
}

/// Draws `batch` in one instanced draw, which takes the lights that reach
/// any of its instances; false, drawing nothing, where it cannot. Batching
/// runs through the shader's runtime toggle or the INSTANCED sibling
/// program (bgfx, whose ports carry no toggle), and the sibling is cooked
/// from the physically-based fragment only, so a run of another model
/// never binds it.
bool draw_instanced(FrameFlushContext &ctx, ForwardDraws &draws,
                    const StaticMeshBatch &batch, const GpuMesh &mesh,
                    std::uint8_t model,
                    ForwardDrawBindings &bindings) noexcept {
  BackendState &backend = ctx.backend;
  const RenderDevice *dev = ctx.dev;
  const ForwardPrograms &programs = *draws.programs;
  const bool viaProgram =
      !programs.useInstancingLocation.valid() &&
      (model == static_cast<std::uint8_t>(ShadingModel::Pbr)) &&
      (programs.instancedProgram != kInvalidDeviceProgram);
  if ((batch.count <= 1U) || mesh.hasSkin || (mesh.indexCount == 0U) ||
      (!programs.useInstancingLocation.valid() && !viaProgram) ||
      !upload_instance_matrices(backend, dev, mesh, ctx.commandBufferView,
                                batch)) {
    return false;
  }
  // Every command of a batch is on the same layers
  // (draw_commands_instance_compatible).
  ForwardDrawReach reach{};
  reach.layers = ctx.commandBufferView.data[batch.first].layers;
  batch_light_bounds(ctx.commandBufferView, batch, mesh, &reach.center,
                     &reach.radius);
  select_forward_draw_lights(draws.program, backend, dev, reach, &bindings);
  if (viaProgram) {
    dev->bind_program(programs.instancedProgram);
  } else {
    dev->set_param_i32(programs.useInstancingLocation, 1);
  }
  ++ctx.frameStats.drawCalls;
  ctx.frameStats.triangleCount += draw_mesh_section_instanced(
      dev, mesh, ctx.commandBufferView.data[batch.first].section, batch.count);
  if (viaProgram) {
    // Back to the run's program, not unconditionally the physically-based
    // one.
    dev->bind_program(draws.bound);
  }
  return true;
}

/// Draws one static batch: instanced where it can, else command by
/// command, each with the lights that reach it.
void draw_batch(FrameFlushContext &ctx, ForwardDraws &draws,
                const StaticMeshBatch &batch, std::uint8_t model,
                ForwardDrawBindings &bindings) noexcept {
  const CommandBufferView &view = ctx.commandBufferView;
  const GpuMesh *mesh = drawable_mesh(ctx, view.data[batch.first]);
  if (mesh == nullptr) {
    return;
  }
  upload_forward_material(draws.program, ctx.backend, ctx.dev,
                          view.data[batch.first], &bindings);
  upload_mesh_streams(ctx.dev, draws.program.programs->meshStreams, *mesh);
  if (draw_instanced(ctx, draws, batch, *mesh, model, bindings)) {
    return;
  }
  for (std::uint32_t local = 0U; local < batch.count; ++local) {
    const DrawCommand &command = view.data[batch.first + local];
    select_forward_command_lights(draws.program, ctx.backend, ctx.dev, command,
                                  *mesh, &bindings);
    draw_forward_command(draws.program, ctx.dev, model, command, *mesh,
                         ctx.viewProjection, &ctx.frameStats);
  }
}

/// Draws the static batches inside [start, end). Batches are built over
/// the whole opaque range and never straddle a run, since batching groups
/// by the key's state bits, which the shading model is part of.
void draw_batched_range(FrameFlushContext &ctx, ForwardDraws &draws,
                        std::size_t start, std::size_t end,
                        std::uint8_t model) noexcept {
  ForwardDrawBindings bindings{};
  bindings.lights = &ctx.lights;
  for (std::size_t i = 0U; i < ctx.opaqueBatchCount; ++i) {
    const StaticMeshBatch &batch = ctx.backend.staticMeshBatches[i];
    const auto first = static_cast<std::size_t>(batch.first);
    if ((first >= start) &&
        ((first + static_cast<std::size_t>(batch.count)) <= end)) {
      draw_batch(ctx, draws, batch, model, bindings);
    }
  }
}

/// Draws commands [start, end) one by one.
void draw_command_range(FrameFlushContext &ctx, ForwardDraws &draws,
                        std::size_t start, std::size_t end,
                        std::uint8_t model) noexcept {
  ForwardDrawBindings bindings{};
  bindings.lights = &ctx.lights;
  for (std::size_t i = start; i < end; ++i) {
    const DrawCommand &command = ctx.commandBufferView.data[i];
    const GpuMesh *mesh = drawable_mesh(ctx, command);
    if (mesh == nullptr) {
      continue;
    }
    select_forward_command_lights(draws.program, ctx.backend, ctx.dev, command,
                                  *mesh, &bindings);
    upload_forward_material(draws.program, ctx.backend, ctx.dev, command,
                            &bindings);
    upload_mesh_streams(ctx.dev, draws.program.programs->meshStreams, *mesh);
    draw_forward_command(draws.program, ctx.dev, model, command, *mesh,
                         ctx.viewProjection, &ctx.frameStats);
  }
}

/// Uploads the camera's position, its forward direction and whether it
/// is orthographic, the view and the view-projection.
void upload_camera(const FrameFlushContext &ctx,
                   const ForwardPrograms &programs) noexcept {
  const RenderDevice *dev = ctx.dev;
  const CameraState &camera = ctx.backend.view().camera;
  if (programs.cameraPosLocation.valid()) {
    dev->set_param_vec3(programs.cameraPosLocation, &camera.position.x);
  }
  if (programs.cameraForwardOrthoLocation.valid()) {
    // xyz the view direction, w 1 when orthographic: the shaders take the
    // constant camera forward as the view vector under orthographic
    // projection, whose parallel rays have no per-pixel eye vector.
    const math::Vec3 forward =
        math::normalize(math::sub(camera.target, camera.position));
    const float forwardOrtho[4] = {
        forward.x, forward.y, forward.z,
        math::projection_is_orthographic(camera.projection) ? 1.0F : 0.0F};
    dev->set_param_vec4(programs.cameraForwardOrthoLocation, forwardOrtho);
  }
  if (programs.viewLocation.valid()) {
    dev->set_param_mat4(programs.viewLocation, &ctx.viewMat.columns[0].x);
  }
  if (programs.viewProjectionLocation.valid()) {
    dev->set_param_mat4(programs.viewProjectionLocation,
                        &ctx.viewProjection.columns[0].x);
  }
}

} // namespace

ForwardDraws begin_forward_draws(const FrameFlushContext &ctx,
                                 const ForwardPrograms &programs) noexcept {
  const BackendState &backend = ctx.backend;
  const RenderDevice *dev = ctx.dev;
  dev->bind_program(programs.program);
  if (programs.timeLocation.valid()) {
    dev->set_param_f32(programs.timeLocation, ctx.timeSeconds);
  }
  upload_camera(ctx, programs);
  if (programs.useInstancingLocation.valid()) {
    dev->set_param_i32(programs.useInstancingLocation, 0);
  }
  upload_pbr_lighting_uniforms(programs, backend, dev, ctx.lights);
  apply_pbr_ibl_uniforms(programs, backend, dev, ctx.ibl);
  upload_pbr_distance_fog_uniforms(programs, dev, ctx.fogSettings);
  upload_pbr_height_fog_uniforms(programs, dev, ctx.heightFogSettings);
  bind_pbr_shadow_uniforms(
      programs, backend, dev, ctx.lights,
      ShadowFamilies{ctx.shadowEnabled, ctx.doSpotShadows, ctx.doPointShadows});
  if (programs.albedoMapLocation.valid()) {
    dev->set_param_i32(programs.albedoMapLocation, 0);
  }
  return ForwardDraws{pbr_forward_draw_program(programs), programs.program,
                      &programs};
}

void draw_forward_runs(FrameFlushContext &ctx, ForwardDraws &draws,
                       std::size_t start, std::size_t end,
                       ForwardRuns runs) noexcept {
  ShadingProgramRun run{};
  for (std::size_t cursor = start;
       next_program_run(ctx.commandBufferView, &cursor, end, &run);) {
    const bool physicallyBased =
        run.programId == static_cast<std::uint8_t>(ShadingModel::Pbr);
    if (physicallyBased && (runs == ForwardRuns::NotPhysicallyBased)) {
      continue;
    }
    bind_run_program(ctx, draws,
                     shading_program(*draws.programs, run.programId));
    if (runs == ForwardRuns::Batched) {
      draw_batched_range(ctx, draws, run.first, run.first + run.count,
                         run.programId);
    } else {
      draw_command_range(ctx, draws, run.first, run.first + run.count,
                         run.programId);
    }
  }
  bind_run_program(ctx, draws, draws.programs->program);
}

void end_forward_draws(const FrameFlushContext &ctx) noexcept {
  ctx.dev->bind_texture_slot(0U, kInvalidDeviceTexture);
  unbind_pbr_shadow_textures(ctx.dev);
  unbind_pbr_ibl_textures(ctx.dev);
  ctx.dev->bind_program(kInvalidDeviceProgram);
}

} // namespace engine::renderer
