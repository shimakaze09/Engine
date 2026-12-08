// The latch initialize_renderer and shutdown_renderer move, which every
// lazy renderer entry point checks so that no work after shutdown rebuilds
// what shutdown destroyed. Ownership contract: no global may lazily
// resurrect a subsystem.

#pragma once

namespace engine::renderer {

/// Opens a renderer lifetime: lazy entry points may build again.
void open_renderer_lifetime() noexcept;
/// Closes the lifetime. Every lazy entry point refuses from now until the
/// next open_renderer_lifetime.
void close_renderer_lifetime() noexcept;
/// True while the lifetime is closed. The first refusal in a closed
/// lifetime logs `reason` as a Warning; later ones log nothing, so a
/// caller that keeps flushing after shutdown logs it once, not once a
/// frame.
bool renderer_work_refused(const char *reason) noexcept;

} // namespace engine::renderer
