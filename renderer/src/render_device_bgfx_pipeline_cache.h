// Keeps the pipelines the bgfx device creates from one run to the next: it
// opens the device's PipelineCache for the GPU and driver the run has, and
// saves it when the device ends. In between bgfx asks the cache about each
// pipeline through its callback (render_device_bgfx.cpp).

#pragma once

namespace engine::renderer::bgfx_backend {

/// Opens the device's pipeline cache with what earlier runs kept for this
/// backend, GPU and driver, under `pipelines` in the per-user directory.
/// It stays closed, so that every pipeline is compiled, with
/// r_pipeline_cache off, on a backend that keeps none, and, logged, without
/// a per-user directory. Valid only after bgfx::init, which finds the GPU.
void open_pipeline_cache() noexcept;

/// Keeps this run's pipelines for the next one, and closes the cache. For
/// after bgfx::shutdown, past which bgfx creates none.
void close_pipeline_cache() noexcept;

} // namespace engine::renderer::bgfx_backend
