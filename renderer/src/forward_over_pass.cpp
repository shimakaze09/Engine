// Implements the forward-over pass declared in forward_over_pass.h, through
// the forward draws the view's passes share (forward_draws.h).

#include "forward_over_pass.h"

#include "command_buffer_context.h"
#include "forward_draws.h"
#include "pass_target.h"
#include "target_formats.h"

#include "engine/renderer/pass_resources.h"

#include <cstddef>
#include <cstdint>

namespace engine::renderer {

namespace {

/// Whether the deferred path left an opaque run for this pass: one of a
/// shading model other than the physically-based one, which alone the
/// G-buffer expresses.
bool has_forward_opaque_run(const FrameFlushContext &ctx) noexcept {
  ShadingProgramRun run{};
  for (std::size_t cursor = 0U; next_program_run(ctx.commandBufferView, &cursor,
                                                 ctx.opaqueCount, &run);) {
    if (run.programId != static_cast<std::uint8_t>(ShadingModel::Pbr)) {
      return true;
    }
  }
  return false;
}

} // namespace

bool draws_forward_over(const FrameFlushContext &ctx) noexcept {
  return (ctx.opaqueCount < ctx.totalCount) ||
         (ctx.deferred && has_forward_opaque_run(ctx));
}

void flush_forward_over_pass(FrameFlushContext &ctx,
                             const ForwardPrograms &programs) noexcept {
  const RenderDevice *dev = ctx.dev;
  if (ctx.deferred) {
    // Without the opaque depth these would draw over every surface; with
    // no way to seed it they draw as the deferred path always has.
    static_cast<void>(seed_scene_depth(ctx));
  }
  bind_pass_target(
      dev, pass_resource_target(ctx.passRes.sceneColor),
      {0, 0, ctx.drawableWidth, ctx.drawableHeight},
      with_formats(kDrawOver, kSceneFormats),
      RenderState{DepthTest::Less, true, BlendMode::Disabled, CullMode::Back});
  ForwardDraws draws = begin_forward_draws(ctx, programs);
  if (ctx.deferred) {
    draw_forward_runs(ctx, draws, 0U, ctx.opaqueCount,
                      ForwardRuns::NotPhysicallyBased);
  }
  if (ctx.opaqueCount < ctx.totalCount) {
    dev->apply_render_state(
        RenderState{DepthTest::Less, false, BlendMode::Alpha, CullMode::None});
    draw_forward_runs(ctx, draws, ctx.opaqueCount, ctx.totalCount,
                      ForwardRuns::All);
    dev->apply_render_state(RenderState{DepthTest::Less, true,
                                        BlendMode::Disabled, CullMode::Back});
  }
  end_forward_draws(ctx);
}

} // namespace engine::renderer
