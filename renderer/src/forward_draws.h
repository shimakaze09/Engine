// Declares what a view's forward-shaded draws share: binding the
// physically-based program with the view's uniforms, drawing a range of
// commands run by run with each run's shading-model program, and letting
// the program and its textures go. The forward path draws its opaque
// surfaces through it, and the forward-over pass draws what the deferred
// path's G-buffer could not express and every path's transparent tail.

#pragma once

#include "command_buffer_flush_internal.h"
#include "forward_programs_state.h"

#include <cstddef>
#include <cstdint>

namespace engine::renderer {

/// The program the view's forward draws have bound, the uniform locations
/// they draw with, and the forward programs both come from.
struct ForwardDraws final {
  ForwardDrawProgram program{};
  DeviceProgramHandle bound = kInvalidDeviceProgram;
  const ForwardPrograms *programs = nullptr;
};

/// Which runs of a range draw_forward_runs draws, and how.
enum class ForwardRuns : std::uint8_t {
  /// Every run, one draw per command.
  All,
  /// Every run, the physically-based model's static batches instanced:
  /// the opaque fast path.
  Batched,
  /// Every run but the physically-based model's, which the G-buffer drew.
  NotPhysicallyBased,
};

/// Binds `programs`' physically-based program and uploads what every
/// forward draw of the view shares: time, camera, view and
/// view-projection, lights, image-based lighting, fog, shadows and the
/// albedo sampler's unit. The caller has bound the scene target and keeps
/// `programs` alive while it draws. Render thread; allocates nothing.
ForwardDraws begin_forward_draws(const FrameFlushContext &ctx,
                                 const ForwardPrograms &programs) noexcept;

/// Draws commands [start, end) of the view's command buffer run by run:
/// the key groups them by shading model, so each run binds its model's
/// program once (with its sampler units) rather than once a draw.
/// `runs` picks which runs draw and how. Leaves the physically-based
/// program bound. Render thread; allocates nothing.
void draw_forward_runs(FrameFlushContext &ctx, ForwardDraws &draws,
                       std::size_t start, std::size_t end,
                       ForwardRuns runs) noexcept;

/// Unbinds the textures the forward draws bound and the program. Render
/// thread.
void end_forward_draws(const FrameFlushContext &ctx) noexcept;

} // namespace engine::renderer
