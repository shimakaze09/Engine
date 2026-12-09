// The image-based light the scene is lit by: the prefiltered specular and
// diffuse irradiance environments, the split-sum BRDF table, and the bake
// that turns a cubemap into them.
#pragma once

#include "engine/renderer/render_settings.h"
#include "engine/renderer/render_view.h"
#include "engine/renderer/texture_loader.h"

namespace engine::renderer {

/// Source cubemap + settings for bake_reflection_probe.
struct ReflectionProbeBakeRequest final {
  TextureHandle sourceCubemap = kInvalidTextureHandle;
  ReflectionProbeBakeSettings settings{};
};

/// Device textures produced by a probe bake (invalid where a stage was
/// unavailable).
struct ReflectionProbeBakeResult final {
  DeviceTextureHandle sourceCubemapTexture{};
  DeviceTextureHandle prefilteredEnvironmentTexture{};
  DeviceTextureHandle irradianceEnvironmentTexture{};
  DeviceTextureHandle brdfLutTexture{};
  ReflectionProbeBakeSettings settings{};
  bool baked = false;
};

/// Prefiltered specular environment; invalid until baked/enabled.
DeviceTextureHandle get_prefiltered_environment_texture() noexcept;
/// Diffuse irradiance environment; invalid until baked/enabled.
DeviceTextureHandle get_irradiance_environment_texture() noexcept;
/// Split-sum BRDF LUT; invalid until rendered/enabled.
DeviceTextureHandle get_brdf_lut_texture() noexcept;
/// Runs the IBL bake for a probe request; ids are 0 where unavailable.
ReflectionProbeBakeResult
bake_reflection_probe(const ReflectionProbeBakeRequest &request) noexcept;

} // namespace engine::renderer
