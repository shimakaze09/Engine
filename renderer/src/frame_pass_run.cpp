// Implements running a frame pass table (frame_pass.h): every enabled
// test is asked first, so each pass that runs knows what the passes after
// it will read, then each pass runs in order, a pass set's with its state
// and its state for the view in the flush context, and what it opens on the
// device is labeled with its name. Apart from the rest of the mechanism,
// which the backend's state includes and which needs no flush context.

#include "frame_pass.h"

#include "command_buffer_flush_internal.h"
#include "gpu_pass_scope.h"

#include <algorithm>
#include <array>

namespace engine::renderer {

namespace {

/// Which passes run this frame, and what those after each one read.
struct FramePlan final {
  std::array<bool, kMaxFramePasses> runs = std::array<bool, kMaxFramePasses>();
  std::array<FrameResourceSet, kMaxFramePasses> readLater =
      std::array<FrameResourceSet, kMaxFramePasses>();
};

/// The states pass `index` of `set` runs with; none without a set.
struct PassStates final {
  void *state = nullptr;
  void *viewState = nullptr;
};

PassStates states_of(FramePassSet *set, std::size_t index,
                     std::size_t view) noexcept {
  if (set == nullptr) {
    return {};
  }
  return {frame_pass_set_state(*set, index),
          frame_pass_set_view_state(*set, index, view)};
}

void enter(FrameFlushContext &ctx, const PassStates &states) noexcept {
  ctx.passState = states.state;
  ctx.passViewState = states.viewState;
}

/// Asks each pass of `passes` (available in `set`, when there is one)
/// whether it runs, then gathers what runs after each.
FramePlan plan(std::span<const FramePass> passes, FramePassSet *set,
               FrameFlushContext &ctx) noexcept {
  FramePlan out{};
  const std::size_t count = std::min(passes.size(), kMaxFramePasses);
  for (std::size_t i = 0U; i < count; ++i) {
    const FramePass &pass = passes[i];
    const bool available = (set == nullptr) || set->available[i];
    enter(ctx, states_of(set, i, ctx.backend.currentView));
    out.runs[i] = available && (pass.run != nullptr) &&
                  ((pass.enabled == nullptr) || pass.enabled(ctx));
  }
  enter(ctx, {});
  FrameResourceSet later = 0U;
  for (std::size_t i = count; i > 0U; --i) {
    out.readLater[i - 1U] = later;
    if (out.runs[i - 1U]) {
      later |= passes[i - 1U].reads;
    }
  }
  return out;
}

void run_planned(std::span<const FramePass> passes, FramePassSet *set,
                 FrameFlushContext &ctx) noexcept {
  const FramePlan planned = plan(passes, set, ctx);
  const std::size_t count = std::min(passes.size(), kMaxFramePasses);
  for (std::size_t i = 0U; i < count; ++i) {
    if (!planned.runs[i]) {
      continue;
    }
    enter(ctx, states_of(set, i, ctx.backend.currentView));
    ctx.readLater = planned.readLater[i];
    const GpuPassScope label(ctx.dev, {nullptr, passes[i].name});
    passes[i].run(ctx);
  }
  enter(ctx, {});
  ctx.readLater = 0U;
}

} // namespace

void run_frame_passes(std::span<const FramePass> passes,
                      FrameFlushContext &ctx) noexcept {
  run_planned(passes, nullptr, ctx);
}

void run_frame_pass_set(FramePassSet &set, FrameFlushContext &ctx) noexcept {
  if (set.initialized) {
    run_planned(set.passes, &set, ctx);
  }
}

} // namespace engine::renderer
