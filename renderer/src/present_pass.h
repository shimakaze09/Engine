// Declares the present row's setup, reload and release, which the frame
// pass set runs on the row's program (present_pass_state.h), and how the
// suites that blit a texture to the back buffer find that program.

#pragma once

#include "present_pass_state.h"

#include "engine/renderer/render_device.h"

namespace engine::renderer {

struct BackendState;

/// Loads the present blit and resolves its input. Soft-fail: a blit that
/// does not load is logged as a Warning, and only player mode loses its
/// present, since the editor overlay presents the scene otherwise. The
/// row still runs, to clear the back buffer, so this returns false only
/// without a device.
bool init_present_program(PresentProgram &present,
                          const RenderDevice *dev) noexcept;

/// Re-reads the program and its input after a shader reload; a blit that
/// lost its input stops drawing, with a Warning. True with a device.
bool resolve_present_program(PresentProgram &present,
                             const RenderDevice *dev) noexcept;

/// Destroys the program and its black texel.
void release_present_program(PresentProgram &present,
                             const RenderDevice *dev) noexcept;

/// The present row's program; null before the frame pass set is built.
/// Its `program` is invalid while the blit is unavailable. Cannot fail.
const PresentProgram *
engine_present_program(const BackendState &backend) noexcept;

} // namespace engine::renderer
