// Implements the scene-capture render-to-texture passes: forward-lit
// opaque and transparent geometry per capture request into dedicated LDR
// targets, deliberately without sky, shadows, or the post stack.
#include "engine/renderer/command_buffer.h"
#include "pass_target.h"
#include "target_formats.h"

#include "command_buffer_capture.h"
#include "command_buffer_context.h"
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

#include "command_buffer_flush_internal.h"
#include "engine/core/cvar.h"
#include "engine/core/debug_draw.h"
#include "engine/core/logging.h"
#include "engine/core/platform.h"
#include "engine/math/mat4.h"
#include "engine/math/transform.h"
#include "engine/renderer/camera.h"
#include "engine/renderer/command_buffer.h"
#include "engine/renderer/gpu_profiler.h"
#include "engine/renderer/light_culling.h"
#include "engine/renderer/mesh_loader.h"
#include "engine/renderer/pass_resources.h"
#include "engine/renderer/post_process_stack.h"
#include "engine/renderer/render_device.h"
#include "engine/renderer/shader_system.h"
#include "engine/renderer/shadow_map.h"
#include "engine/renderer/texture_loader.h"
#include "forward_programs_state.h"
#include "instance_set_pass.h"
#include "offscreen_instance_sets.h"

namespace engine::renderer {

/// A capture starts from the scene's clear colour and the far plane;
/// nothing reads its depth after it.
constexpr PassAttachments kCaptureAttachments{
    .colorLoad = LoadOp::Clear,
    .depthLoad = LoadOp::Clear,
    .depthStore = StoreOp::DontCare,
    .clearColor = {kClearRed, kClearGreen, kClearBlue, 1.0F},
    .formats = &kCaptureFormats};

OffscreenSceneInputs offscreen_scene_inputs(FrameFlushContext &ctx) noexcept {
  OffscreenSceneInputs inputs{};
  inputs.backend = &ctx.backend;
  inputs.dev = ctx.dev;
  inputs.registry = ctx.registry;
  inputs.mainView = ctx.commandBufferView;
  inputs.mainOpaqueCount = ctx.opaqueCount;
  inputs.mainTotalCount = ctx.totalCount;
  inputs.auxiliaryView = ctx.auxiliaryView;
  inputs.auxiliaryOpaqueCount = ctx.auxiliaryOpaqueCount;
  inputs.lights = &ctx.lights;
  inputs.timeSeconds = ctx.timeSeconds;
  inputs.fogSettings = ctx.fogSettings;
  inputs.heightFogSettings = ctx.heightFogSettings;
  inputs.frameStats = &ctx.frameStats;
  return inputs;
}

namespace {

/// Binds `inputs`' physically-based program and uploads what every draw of
/// one offscreen camera shares: the time, the camera, the lights, the fog,
/// the shadows (none: no capture's camera has a shadow map of its own) and
/// the image-based light.
void begin_offscreen_programs(const OffscreenSceneInputs &inputs,
                              const OffscreenCamera &camera,
                              const math::Mat4 &viewProjection,
                              const IblSelection &ibl) noexcept {
  const ForwardPrograms &programs = *inputs.programs;
  BackendState &backend = *inputs.backend;
  const RenderDevice *dev = inputs.dev;
  dev->bind_program(programs.program);
  if (programs.timeLocation.valid()) {
    dev->set_param_f32(programs.timeLocation, inputs.timeSeconds);
  }
  if (programs.cameraPosLocation.valid()) {
    dev->set_param_vec3(programs.cameraPosLocation, &camera.position.x);
  }
  if (programs.viewLocation.valid()) {
    dev->set_param_mat4(programs.viewLocation, &camera.view.columns[0].x);
  }
  if (programs.viewProjectionLocation.valid()) {
    dev->set_param_mat4(programs.viewProjectionLocation,
                        &viewProjection.columns[0].x);
  }
  if (programs.useInstancingLocation.valid()) {
    dev->set_param_i32(programs.useInstancingLocation, 0);
  }
  upload_pbr_lighting_uniforms(programs, backend, dev, *inputs.lights);
  upload_pbr_distance_fog_uniforms(programs, dev, inputs.fogSettings);
  upload_pbr_height_fog_uniforms(programs, dev, inputs.heightFogSettings);
  bind_pbr_shadow_uniforms(programs, backend, dev, *inputs.lights,
                           ShadowFamilies{});
  apply_pbr_ibl_uniforms(programs, backend, dev, ibl);
  if (programs.albedoMapLocation.valid()) {
    dev->set_param_i32(programs.albedoMapLocation, 0);
  }
}

/// Whether `camera` draws `command`: one of `requiredMask`'s passes wants
/// it, when that is set, and it is on a layer the camera's culling mask
/// takes in.
bool offscreen_view_draws(const OffscreenCamera &camera,
                          const DrawCommand &command,
                          std::uint16_t requiredMask) noexcept {
  return ((requiredMask == 0U) || ((command.passMask & requiredMask) != 0U)) &&
         ((command.layers & camera.cullingMask) != 0U);
}

} // namespace

void draw_offscreen_scene(const OffscreenSceneInputs &inputs,
                          const OffscreenCamera &camera,
                          const IblSelection &ibl) noexcept {
  BackendState &backend = *inputs.backend;
  const RenderDevice *dev = inputs.dev;
  const ForwardPrograms &programs = *inputs.programs;
  const std::size_t auxiliaryTotal =
      static_cast<std::size_t>(inputs.auxiliaryView.count);
  if (((inputs.mainView.data == nullptr) || (inputs.mainTotalCount == 0U)) &&
      (auxiliaryTotal == 0U) && (camera.setView == 0U)) {
    return;
  }

  const math::Mat4 viewProjection = math::mul(camera.projection, camera.view);
  begin_offscreen_programs(inputs, camera, viewProjection, ibl);

  // Offscreen renders share their programs, and their GL uniform state,
  // with the main forward pass, so every draw here sets its own material
  // uniforms even when its materials never use them; otherwise a draw
  // would silently keep whatever texture the last forward draw left bound.
  // Parameter locations are registry-global by name, so one location set
  // serves every shading program.
  const ForwardDrawProgram program = pbr_forward_draw_program(programs);

  // A capture shades each material with its own program, as the main view
  // does: the key groups draws by program, so each run binds its program
  // once. A newly bound program gets its sampler units again, since a
  // sampler left at its default unit aliases whatever sits there.
  DeviceProgramHandle boundProgram = programs.program;
  auto bindProgramForRun = [&](DeviceProgramHandle runProgram) {
    if (runProgram == boundProgram) {
      return;
    }
    dev->bind_program(runProgram);
    boundProgram = runProgram;
    apply_pbr_ibl_uniforms(programs, backend, dev, ibl);
    if (programs.albedoMapLocation.valid()) {
      dev->set_param_i32(programs.albedoMapLocation, 0);
    }
  };

  // Commands render prep culled for the main camera but flagged for this
  // camera ride in the auxiliary list.
  auto drawRange = [&](const CommandBufferView &view, std::size_t start,
                       std::size_t end, std::uint16_t requiredMask) {
    // A mesh showing the target being rendered is drawn without it rather
    // than sampling it.
    ForwardDrawBindings bindings{};
    bindings.passTarget = camera.renderTarget;
    bindings.lights = inputs.lights;
    ShadingProgramRun run{};
    for (std::size_t cursor = start;
         (view.data != nullptr) &&
         next_program_run(view, &cursor, end, &run);) {
      for (std::size_t i = run.first; i < (run.first + run.count); ++i) {
        const DrawCommand &command = view.data[i];
        if (!offscreen_view_draws(camera, command, requiredMask)) {
          continue;
        }
        const GpuMesh *mesh = lookup_gpu_mesh(inputs.registry, command.mesh);
        if ((mesh == nullptr) || (mesh->geometry == kInvalidDeviceGeometry) ||
            (mesh->vertexCount == 0U)) {
          continue;
        }
        // Bound at the run's first drawable command; the rest find it
        // bound already.
        bindProgramForRun(shading_program(programs, run.programId));
        select_forward_command_lights(program, backend, dev, command, *mesh,
                                      &bindings);
        upload_forward_material(program, backend, dev, command, &bindings);
        upload_mesh_streams(dev, programs.meshStreams, *mesh);
        draw_forward_command(program, dev, run.programId, command, *mesh,
                             viewProjection, inputs.frameStats);
      }
    }
  };

  dev->apply_render_state(
      RenderState{DepthTest::Less, true, BlendMode::Disabled, camera.cull});
  drawRange(inputs.mainView, 0U, inputs.mainOpaqueCount, 0U);
  if (camera.auxiliaryMask != 0U) {
    drawRange(inputs.auxiliaryView, 0U, inputs.auxiliaryOpaqueCount,
              camera.auxiliaryMask);
  }
  draw_offscreen_instance_sets(inputs, camera, program, boundProgram);

  if ((inputs.mainOpaqueCount < inputs.mainTotalCount) ||
      (inputs.auxiliaryOpaqueCount < auxiliaryTotal)) {
    dev->apply_render_state(
        RenderState{DepthTest::Less, false, BlendMode::Alpha, CullMode::None});
    drawRange(inputs.mainView, inputs.mainOpaqueCount, inputs.mainTotalCount,
              0U);
    if (camera.auxiliaryMask != 0U) {
      drawRange(inputs.auxiliaryView, inputs.auxiliaryOpaqueCount,
                auxiliaryTotal, camera.auxiliaryMask);
    }
  }
  dev->apply_render_state(
      RenderState{DepthTest::Less, true, BlendMode::Disabled, CullMode::Back});
  dev->bind_texture_slot(0U, kInvalidDeviceTexture);
  dev->bind_program(kInvalidDeviceProgram);
}

void flush_scene_captures(FrameFlushContext &ctx,
                          const ForwardPrograms &programs,
                          const InstanceSetResources *sets) noexcept {
  BackendState &backend = ctx.backend;
  const RenderDevice *dev = ctx.dev;
  OffscreenSceneInputs inputs = offscreen_scene_inputs(ctx);
  inputs.programs = &programs;
  inputs.sets = sets;
  inputs.setList =
      (ctx.viewDesc != nullptr) ? ctx.viewDesc->instanceSets : nullptr;
  const std::size_t captureCount = scene_capture_request_count();
  for (std::size_t captureIndex = 0U; captureIndex < captureCount;
       ++captureIndex) {
    const SceneCaptureRequest &request =
        renderer_context().sceneCaptureRequests[captureIndex];
    const int captureWidth = static_cast<int>(request.width);
    const int captureHeight = static_cast<int>(request.height);
    if (!ensure_scene_capture_target(backend, dev, captureIndex, captureWidth,
                                     captureHeight)) {
      continue;
    }

    const SceneCaptureTarget &target =
        backend.sceneCaptureTargets[captureIndex];
    const float captureAspect = static_cast<float>(captureWidth) /
                                static_cast<float>(captureHeight);
    OffscreenCamera camera{};
    camera.view = math::look_at(request.camera.position, request.camera.target,
                                request.camera.up);
    camera.projection = camera_projection_matrix(request.camera, captureAspect);
    camera.position = request.camera.position;
    camera.auxiliaryMask = static_cast<std::uint16_t>(
        kPassCaptureBase << static_cast<unsigned int>(captureIndex));
    camera.cullingMask = request.camera.cullingMask;
    camera.renderTarget = target.colorTexture;
    // The culls run outside any target, so before the capture's is bound.
    camera.setView = record_capture_instance_sets(
        ctx, sets, static_cast<std::uint32_t>(captureIndex), camera.cullingMask,
        math::mul(camera.projection, camera.view));
    bind_pass_target(dev, target.target, {0, 0, captureWidth, captureHeight},
                     kCaptureAttachments,
                     RenderState{DepthTest::Less, true, BlendMode::Disabled,
                                 CullMode::Back});
    // Captures skip sky and IBL by design.
    draw_offscreen_scene(inputs, camera, IblSelection{});
  }
  if ((captureCount > 0U) && (dev != nullptr) &&
      (dev->bind_render_target != nullptr)) {
    unbind_pass_target(dev);
  }
}

} // namespace engine::renderer
