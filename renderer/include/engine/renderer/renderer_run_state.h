// The renderer state one run leaves behind for the next: the active camera,
// the Game view size, the last frame's stats, capture and probe requests,
// skin palettes and the sky binding.

#pragma once

namespace engine::renderer {

/// Resets the per-run public renderer state (active camera, scene viewport,
/// last frame stats, capture requests, skybox binding) without touching the
/// backend; EnginePipeline::teardown calls it so no run residue survives
/// into a later run, and shutdown_renderer already calls it.
void reset_renderer_public_state() noexcept;

} // namespace engine::renderer
