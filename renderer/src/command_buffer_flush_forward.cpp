// Implements the forward path: the scene target cleared and the opaque
// surfaces drawn into it, each shading model's run with its program and
// the static batches instanced (forward_draws.h), then the GPU instance
// sets the camera culled (forward_instance_sets.h). The sky and the
// transparent tail are passes of their own after it.
#include "command_buffer_context.h"
#include "command_buffer_flush_internal.h"
#include "forward_draws.h"
#include "forward_instance_sets.h"
#include "pass_target.h"
#include "target_formats.h"

#include "engine/renderer/gpu_profiler.h"
#include "engine/renderer/pass_resources.h"

namespace engine::renderer {

/// The forward path starts the scene from its clear colour and the far
/// plane; the passes after it read both.
constexpr PassAttachments kSceneClear{
    .colorLoad = LoadOp::Clear,
    .depthLoad = LoadOp::Clear,
    .clearColor = {kClearRed, kClearGreen, kClearBlue, 1.0F},
    .formats = &kSceneFormats};

void flush_forward_path(FrameFlushContext &ctx,
                        const ForwardPrograms &programs) noexcept {
  const RenderDevice *dev = ctx.dev;
  gpu_profiler_begin_pass(GpuPassId::Scene);
  bind_pass_target(
      dev, pass_resource_target(ctx.passRes.sceneColor),
      {0, 0, ctx.drawableWidth, ctx.drawableHeight}, kSceneClear,
      RenderState{DepthTest::Less, true, BlendMode::Disabled, CullMode::Back});
  ForwardDraws draws = begin_forward_draws(ctx, programs);
  draw_forward_runs(ctx, draws, 0U, ctx.opaqueCount, ForwardRuns::Batched);
  draw_forward_instance_sets(ctx, draws);
  end_forward_draws(ctx);
  gpu_profiler_end_pass(GpuPassId::Scene);
}

} // namespace engine::renderer
