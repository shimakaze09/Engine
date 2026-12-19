// Implements the bloom pass's flush declared in bloom_pass.h: the bright
// pass into the top of the view's chain, then down the chain and back up
// it.

#include "bloom_pass.h"
#include "pass_target.h"
#include "target_formats.h"

#include "command_buffer_flush_internal.h"
#include "command_buffer_post_resources.h"

#include "engine/renderer/gpu_profiler.h"

namespace engine::renderer {

namespace {

/// Level `to` of `chain`, drawn from level `from`.
MipStep bloom_step(const BloomViewTargets &chain, int to, int from) noexcept {
  return MipStep{chain.targets[to],    chain.widths[to],   chain.heights[to],
                 chain.textures[from], chain.widths[from], chain.heights[from]};
}

/// Writes the bright part of the view's image into the chain's top level,
/// four taps a quarter of a top-level texel from its centre, so each
/// texel averages the 2 to 4 drawable pixels per side it covers.
void draw_threshold(const FrameFlushContext &ctx,
                    const BloomPassResources &pass,
                    const BloomViewTargets &chain) noexcept {
  const RenderDevice *dev = ctx.dev;
  bind_pass_target(dev, chain.targets[0],
                   {0, 0, chain.widths[0], chain.heights[0]},
                   with_formats(kOverwriteColor, kPostChainFormats),
                   fullscreen_post_state());
  dev->bind_program(pass.threshold.program);
  dev->bind_texture_slot(0U, post_chain_input(ctx));
  if (pass.threshold.input.valid()) {
    dev->set_param_i32(pass.threshold.input, 0);
  }
  if (pass.threshold.value.valid()) {
    const float params[4] = {ctx.backend.cvars.bloomThreshold.get_float(),
                             0.0F, 1.0F / static_cast<float>(chain.widths[0]),
                             1.0F / static_cast<float>(chain.heights[0])};
    dev->set_param_vec4(pass.threshold.value, params);
  }
  dev->draw(ctx.backend.emptyGeometry, PrimitiveTopology::Triangles, 0, 3);
}

} // namespace

bool bloom_active(const BloomPassResources &pass,
                  const FrameFlushContext &ctx) noexcept {
  return pass.available && ctx.backend.cvars.bloom.get_bool();
}

DeviceTextureHandle flush_bloom_pass(FrameFlushContext &ctx,
                                     const BloomPassResources &pass,
                                     BloomViewTargets &chain) noexcept {
  const RenderDevice *dev = ctx.dev;
  if (!ensure_bloom_targets(chain, dev, ctx.drawableWidth,
                            ctx.drawableHeight)) {
    return kInvalidDeviceTexture;
  }
  gpu_profiler_begin_pass(GpuPassId::Bloom);
  draw_threshold(ctx, pass, chain);
  const DeviceGeometryHandle geometry = ctx.backend.emptyGeometry;
  dev->bind_program(pass.downsample.program);
  for (int i = 1; i < chain.levelCount; ++i) {
    draw_mip_step(dev, geometry, bloom_step(chain, i, i - 1),
                  pass.downsample.input, pass.downsample.value);
  }
  dev->bind_program(pass.upsample.program);
  for (int i = chain.levelCount - 2; i >= 0; --i) {
    draw_mip_step(dev, geometry, bloom_step(chain, i, i + 1),
                  pass.upsample.input, pass.upsample.value);
  }
  dev->bind_texture_slot(0U, kInvalidDeviceTexture);
  dev->bind_program(kInvalidDeviceProgram);
  gpu_profiler_end_pass(GpuPassId::Bloom);
  return chain.textures[0];
}

} // namespace engine::renderer
