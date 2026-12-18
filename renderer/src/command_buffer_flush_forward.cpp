// Implements the forward path: the scene target cleared and the opaque
// surfaces drawn into it, each shading model's run with its program and
// the static batches instanced (forward_draws.h), then the GPU instance
// sets the camera culled (forward_instance_sets.h), and those its second
// occlusion phase reveals (instance_set_reveal.h). The sky and the
// transparent tail are passes of their own after it.
#include "command_buffer_context.h"
#include "command_buffer_flush_internal.h"
#include "forward_draws.h"
#include "forward_instance_sets.h"
#include "instance_set_reveal.h"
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

namespace {

/// The second occlusion phase draws over what the first left.
constexpr PassAttachments kSceneLoad = with_formats(kDrawOver, kSceneFormats);

void bind_scene(const FrameFlushContext &ctx,
                const PassAttachments &ops) noexcept {
  bind_pass_target(
      ctx.dev, pass_resource_target(ctx.passRes.sceneColor),
      {0, 0, ctx.drawableWidth, ctx.drawableHeight}, ops,
      RenderState{DepthTest::Less, true, BlendMode::Disabled, CullMode::Back});
}

} // namespace

void flush_forward_path(FrameFlushContext &ctx,
                        const ForwardPrograms &programs) noexcept {
  gpu_profiler_begin_pass(GpuPassId::Scene);
  bind_scene(ctx, kSceneClear);
  ForwardDraws draws = begin_forward_draws(ctx, programs);
  draw_forward_runs(ctx, draws, 0U, ctx.opaqueCount, ForwardRuns::Batched);
  draw_forward_instance_sets(ctx, draws, false);
  if (!ctx.deferred && reveal_instance_sets(ctx)) {
    bind_scene(ctx, kSceneLoad);
    ForwardDraws revealed = begin_forward_draws(ctx, programs);
    draw_forward_instance_sets(ctx, revealed, true);
  }
  end_forward_draws(ctx);
  gpu_profiler_end_pass(GpuPassId::Scene);
}

} // namespace engine::renderer
