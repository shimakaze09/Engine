// Implements running a frame pass table (frame_pass.h): each pass in
// order when its enabled test passes, a pass set's with the state it owns
// in FrameFlushContext::passState. Apart from the rest of the mechanism,
// which the backend's state includes and which needs no flush context.

#include "frame_pass.h"

#include "command_buffer_flush_internal.h"

namespace engine::renderer {

namespace {

void run_pass(const FramePass &pass, void *state,
              FrameFlushContext &ctx) noexcept {
  if ((pass.run != nullptr) &&
      ((pass.enabled == nullptr) || pass.enabled(ctx))) {
    ctx.passState = state;
    pass.run(ctx);
    ctx.passState = nullptr;
  }
}

} // namespace

void run_frame_passes(std::span<const FramePass> passes,
                      FrameFlushContext &ctx) noexcept {
  for (const FramePass &pass : passes) {
    run_pass(pass, nullptr, ctx);
  }
}

void run_frame_pass_set(FramePassSet &set, FrameFlushContext &ctx) noexcept {
  if (!set.initialized) {
    return;
  }
  for (std::size_t i = 0U; i < set.passes.size(); ++i) {
    if (set.available[i]) {
      run_pass(set.passes[i], frame_pass_set_state(set, i), ctx);
    }
  }
}

} // namespace engine::renderer
