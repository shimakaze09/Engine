// Declares private IBL bake helpers (prefiltered environment, irradiance,
// BRDF LUT) shared by backend init/teardown and the frame flush.
// Split out of command_buffer.cpp (REVIEW_FINDINGS A1).

#pragma once

#include <cstdint>

#include "command_buffer_context.h"
#include "engine/renderer/render_device.h"
#include "engine/renderer/render_settings.h"

namespace engine::renderer {

/// Reads the r_env_* size cvars through the flush's handle references into
/// normalized ReflectionProbeBakeSettings; a per-frame read, so it scans no
/// name and takes no lock once the references have resolved.
ReflectionProbeBakeSettings
cvar_reflection_probe_bake_settings(const FlushCVars &cvars) noexcept;
/// Prefilters `source` into `set`'s specular environment map and returns
/// it (invalid when unavailable). Re-bakes when the source or the bake
/// settings change; the source's texture carries a generation, so a new
/// environment that reuses a released one's device handle re-bakes, and
/// its version re-bakes a cubemap re-rendered in place.
DeviceTextureHandle ensure_prefiltered_environment(
    BackendState &backend, const RenderDevice *dev, IblEnvironmentSet &set,
    const IblBakeSource &source, ReflectionProbeBakeSettings settings) noexcept;
/// Convolves `source` into `set`'s diffuse irradiance map and returns it
/// (invalid when unavailable). Re-bakes on the same changes as the
/// prefilter.
DeviceTextureHandle ensure_irradiance_environment(
    BackendState &backend, const RenderDevice *dev, IblEnvironmentSet &set,
    const IblBakeSource &source, ReflectionProbeBakeSettings settings) noexcept;
/// Destroys `set`'s two maps and clears what they were baked from.
void release_baked_environment(IblEnvironmentSet &set) noexcept;
/// Renders the split-sum BRDF LUT if needed and returns it (invalid when
/// unavailable).
DeviceTextureHandle ensure_brdf_lut(BackendState &backend,
                                    const RenderDevice *dev,
                                    ReflectionProbeBakeSettings settings) noexcept;
/// Destroys `bake`'s shader programs and leaves the bake unavailable.
void release_environment_bake_programs(EnvironmentBakePrograms &bake) noexcept;
/// Releases the sky's baked maps and the bake's programs; a probe's maps
/// belong to its slot.
void destroy_environment_bake_resources(BackendState &backend) noexcept;
/// Releases the BRDF LUT texture.
void destroy_brdf_lut_resources(BackendState &backend) noexcept;

} // namespace engine::renderer
