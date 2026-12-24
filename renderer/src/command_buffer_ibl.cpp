// Implements the IBL bake path for the renderer backend: prefiltered
// specular environment, diffuse irradiance convolution, and the split-sum
// BRDF LUT, which the sky's environment and every reflection probe bake
// through.

#include "command_buffer_ibl.h"
#include "pass_target.h"

#include "command_buffer_context.h"
#include "command_buffer_sky.h"
#include "cube_faces.h"
#include "target_formats.h"

#include <algorithm>
#include <array>
#include <cmath>
#include <cstddef>
#include <cstdint>
#include <cstdio>
#include <cstring>
#include <vector>

#include "engine/core/cvar.h"
#include "engine/core/logging.h"
#include "engine/core/platform.h"
#include "engine/math/mat4.h"
#include "engine/renderer/camera.h"
#include "engine/renderer/gpu_profiler.h"
#include "engine/renderer/light_culling.h"
#include "engine/renderer/mesh_loader.h"
#include "engine/renderer/pass_resources.h"
#include "engine/renderer/render_device.h"
#include "engine/renderer/render_settings.h"
#include "engine/renderer/shader_system.h"
#include "engine/renderer/shadow_map.h"
#include "engine/renderer/texture_loader.h"

namespace engine::renderer {

namespace {

int cubemap_mip_size(int faceSize, int mipLevel) noexcept {
  int size = faceSize;
  for (int mip = 0; mip < mipLevel; ++mip) {
    size = std::max(1, size / 2);
  }
  return size;
}

std::uint32_t positive_cvar_u32(const core::CVarRef &cvar,
                                int fallback) noexcept {
  const int value = cvar.get_int(fallback);
  return (value > 0) ? static_cast<std::uint32_t>(value) : 0U;
}

/// Binds one face of a bake's cubemap, `size` texels square, which the
/// bake's fullscreen draw covers.
void bind_bake_face(const RenderDevice *dev, RenderTargetHandle face,
                    int size) noexcept {
  bind_pass_target(dev, face, {0, 0, size, size},
                   with_formats(kOverwriteColor, kBakeFaceFormats));
}

/// Returns the device to the engine's ambient scene state after an
/// offscreen bake: back buffer bound, opaque-scene render state. The
/// frame passes re-apply their own viewport before drawing.
void restore_scene_state(const RenderDevice *dev) noexcept {
  unbind_pass_target(dev);
  dev->apply_render_state(RenderState{DepthTest::Less, true,
                                      BlendMode::Disabled, CullMode::Back});
}

/// Cube-face color render target over one mip of a bake cubemap; invalid
/// when the attachment combination is unsupported.
RenderTargetHandle create_face_target(const RenderDevice *dev,
                                      DeviceTextureHandle cubemap, int face,
                                      int mip) noexcept {
  RenderTargetDesc desc{};
  desc.colorCount = 1U;
  desc.colors[0].texture = cubemap;
  desc.colors[0].face = static_cast<CubeFace>(face);
  desc.colors[0].mipLevel = mip;
  // Each bake draws the whole face as its first pass.
  desc.firstPassWritesAll = true;
  return dev->create_render_target(desc);
}

/// Empty bake cubemap (kBakeFaceFormats) with an explicit mip count.
DeviceTextureHandle create_bake_cubemap(const RenderDevice *dev, int faceSize,
                                        int mipLevels) noexcept {
  TextureDesc desc{};
  desc.kind = TextureKind::Cube;
  desc.format = kBakeFaceFormats.colors[0];
  desc.width = faceSize;
  desc.mipLevels = mipLevels;
  desc.filter =
      (mipLevels > 1) ? TextureFilter::LinearMipmap : TextureFilter::Linear;
  desc.wrap = TextureWrap::ClampEdge;
  return dev->create_texture(desc);
}

/// True when the device exposes every operation the bake path drives.
bool bake_device_ready(const RenderDevice *dev) noexcept {
  return (dev != nullptr) && (dev->create_texture != nullptr) &&
         (dev->create_render_target != nullptr) &&
         (dev->destroy_render_target != nullptr) &&
         (dev->bind_render_target != nullptr) &&
         (dev->apply_render_state != nullptr) && (dev->draw != nullptr) &&
         (dev->bind_texture_slot != nullptr);
}

/// The planes a bake's face camera sees between: the skybox cube it draws
/// is all that has to fit.
constexpr float kBakeNearPlane = 0.1F;
constexpr float kBakeFarPlane = 10.0F;

/// Destroys `cube`'s texture and forgets what it was baked from.
void release_baked_cube(BakedCube &cube) noexcept {
  const RenderDevice *dev = render_device();
  if ((cube.texture != kInvalidDeviceTexture) && (dev != nullptr) &&
      (dev->destroy_texture != nullptr)) {
    dev->destroy_texture(cube.texture);
  }
  cube = BakedCube{};
}

/// Draws the six faces of level `mip` of `cube` with `bake`, the program
/// bound. False when the device refuses one of them as a target.
bool draw_baked_level(const BackendState &backend, const RenderDevice *dev,
                      const EnvironmentBakeProgram &bake, const BakedCube &cube,
                      int mip) noexcept {
  const int size = cubemap_mip_size(cube.faceSize, mip);
  if (bake.roughness.valid()) {
    const float roughness =
        (cube.mipLevels > 1)
            ? static_cast<float>(mip) / static_cast<float>(cube.mipLevels - 1)
            : 0.0F;
    dev->set_param_f32(bake.roughness, roughness);
  }

  bool drawn = true;
  std::array<RenderTargetHandle, kCubeFaceCount> faceTargets{};
  for (std::size_t face = 0U; face < faceTargets.size(); ++face) {
    faceTargets[face] =
        create_face_target(dev, cube.texture, static_cast<int>(face), mip);
    if (faceTargets[face].value == 0U) {
      drawn = false;
      break;
    }
    bind_bake_face(dev, faceTargets[face], size);
    if (bake.view.valid()) {
      const math::Mat4 view = cube_face_view(math::Vec3{}, face);
      dev->set_param_mat4(bake.view, &view.columns[0].x);
    }
    dev->draw(backend.skyboxGeometry, PrimitiveTopology::Triangles, 0,
              kSkyboxVertexCount);
  }
  release_pass_targets(dev, faceTargets);
  return drawn;
}

/// Draws every level of `cube` from its source with `bake`, then hands the
/// device back in the scene's state. False when a level could not be drawn.
bool draw_baked_cube(const BackendState &backend, const RenderDevice *dev,
                     const EnvironmentBakeProgram &bake,
                     const BakedCube &cube) noexcept {
  dev->apply_render_state(RenderState{DepthTest::Disabled, true,
                                      BlendMode::Disabled, CullMode::None});
  dev->bind_program(bake.program);
  dev->bind_texture_slot(0U, cube.source.cubemap);
  if (bake.environment.valid()) {
    dev->set_param_i32(bake.environment, 0);
  }
  if (bake.projection.valid()) {
    const math::Mat4 projection =
        cube_face_projection(kBakeNearPlane, kBakeFarPlane);
    dev->set_param_mat4(bake.projection, &projection.columns[0].x);
  }

  bool drawn = true;
  for (int mip = 0; drawn && (mip < cube.mipLevels); ++mip) {
    drawn = draw_baked_level(backend, dev, bake, cube, mip);
  }

  dev->bind_texture_slot(0U, kInvalidDeviceTexture);
  dev->bind_program(kInvalidDeviceProgram);
  restore_scene_state(dev);
  return drawn;
}

/// Makes `cube` the one `wanted` describes, without a texture, by baking it
/// with `bake` unless it already is, and returns its texture. Invalid when
/// the bake is unavailable or failed; a failed one leaves `cube` empty.
DeviceTextureHandle ensure_baked_cube(const BackendState &backend,
                                      const RenderDevice *dev,
                                      const EnvironmentBakeProgram &bake,
                                      BakedCube &cube,
                                      const BakedCube &wanted) noexcept {
  if (!bake.available || (wanted.source.cubemap == kInvalidDeviceTexture) ||
      !bake_device_ready(dev)) {
    return kInvalidDeviceTexture;
  }
  if ((cube.texture != kInvalidDeviceTexture) &&
      (cube.source == wanted.source) && (cube.faceSize == wanted.faceSize) &&
      (cube.mipLevels == wanted.mipLevels)) {
    return cube.texture;
  }
  // A bake is rendered once and kept, so none starts on a frame a
  // swapchain reset applies to; the next frame bakes instead.
  if (device_frame_applies_reset(dev)) {
    return cube.texture;
  }

  release_baked_cube(cube);
  BakedCube baked = wanted;
  baked.texture = create_bake_cubemap(dev, wanted.faceSize, wanted.mipLevels);
  if (baked.texture == kInvalidDeviceTexture) {
    return kInvalidDeviceTexture;
  }
  if (!draw_baked_cube(backend, dev, bake, baked)) {
    char message[128] = {};
    std::snprintf(message, sizeof(message),
                  "%s render target unavailable; bake aborted", bake.name);
    core::log_message(core::LogLevel::Warning, "renderer", message);
    dev->destroy_texture(baked.texture);
    return kInvalidDeviceTexture;
  }
  cube = baked;
  return cube.texture;
}

} // namespace

ReflectionProbeBakeSettings
cvar_reflection_probe_bake_settings(const FlushCVars &cvars) noexcept {
  ReflectionProbeBakeSettings settings{};
  settings.prefilteredFaceSize = positive_cvar_u32(cvars.envPrefilterSize, 128);
  settings.prefilteredMipLevels = positive_cvar_u32(cvars.envPrefilterMips, 5);
  settings.irradianceFaceSize = positive_cvar_u32(cvars.envIrradianceSize, 32);
  settings.brdfLutSize = positive_cvar_u32(cvars.envBrdfLutSize, 512);
  return normalize_reflection_probe_bake_settings(settings);
}

void release_baked_environment(IblEnvironmentSet &set) noexcept {
  release_baked_cube(set.prefiltered);
  release_baked_cube(set.irradiance);
}

void release_environment_bake_program(EnvironmentBakeProgram &bake) noexcept {
  if (bake.shader != kInvalidShaderProgram) {
    destroy_shader_program(bake.shader);
    bake.shader = ShaderProgramHandle{};
  }
  bake.program = kInvalidDeviceProgram;
  bake.available = false;
}

void destroy_environment_bake_resources(BackendState &backend) noexcept {
  release_baked_environment(backend.skyEnvironment);
  release_environment_bake_program(backend.environmentPrefilter);
  release_environment_bake_program(backend.environmentIrradiance);
}

DeviceTextureHandle
ensure_prefiltered_environment(BackendState &backend, const RenderDevice *dev,
                               IblEnvironmentSet &set,
                               const IblBakeSource &source,
                               ReflectionProbeBakeSettings settings) noexcept {
  if (!backend.cvars.envPrefilter.get_bool(true)) {
    return kInvalidDeviceTexture;
  }
  settings = normalize_reflection_probe_bake_settings(settings);
  BakedCube wanted{};
  wanted.source = source;
  wanted.faceSize = static_cast<int>(settings.prefilteredFaceSize);
  wanted.mipLevels = static_cast<int>(settings.prefilteredMipLevels);
  return ensure_baked_cube(backend, dev, backend.environmentPrefilter,
                           set.prefiltered, wanted);
}

DeviceTextureHandle
ensure_irradiance_environment(BackendState &backend, const RenderDevice *dev,
                              IblEnvironmentSet &set,
                              const IblBakeSource &source,
                              ReflectionProbeBakeSettings settings) noexcept {
  if (!backend.cvars.envIrradiance.get_bool(true)) {
    return kInvalidDeviceTexture;
  }
  settings = normalize_reflection_probe_bake_settings(settings);
  BakedCube wanted{};
  wanted.source = source;
  wanted.faceSize = static_cast<int>(settings.irradianceFaceSize);
  wanted.mipLevels = 1;
  return ensure_baked_cube(backend, dev, backend.environmentIrradiance,
                           set.irradiance, wanted);
}

/// Destroys or releases the requested object, handle, or resource for brdf lut resources.
void destroy_brdf_lut_resources(BackendState &backend) noexcept {
  const RenderDevice *dev = render_device();
  if ((backend.brdfLutTexture != kInvalidDeviceTexture) && (dev != nullptr) &&
      (dev->destroy_texture != nullptr)) {
    dev->destroy_texture(backend.brdfLutTexture);
  }
  backend.brdfLutTexture = kInvalidDeviceTexture;
  if (backend.environmentBrdfLutShaderHandle != kInvalidShaderProgram) {
    destroy_shader_program(backend.environmentBrdfLutShaderHandle);
    backend.environmentBrdfLutShaderHandle = ShaderProgramHandle{};
  }
  backend.environmentBrdfLutProgram = kInvalidDeviceProgram;
  backend.environmentBrdfLutAvailable = false;
  backend.brdfLutSize = 0;
}

DeviceTextureHandle
ensure_brdf_lut(BackendState &backend, const RenderDevice *dev,
                ReflectionProbeBakeSettings settings) noexcept {
  if (!backend.environmentBrdfLutAvailable ||
      !backend.cvars.envBrdfLut.get_bool(true) || !bake_device_ready(dev)) {
    return kInvalidDeviceTexture;
  }

  settings = normalize_reflection_probe_bake_settings(settings);
  const int lutSize = static_cast<int>(settings.brdfLutSize);
  if ((backend.brdfLutTexture != kInvalidDeviceTexture) &&
      (backend.brdfLutSize == lutSize)) {
    return backend.brdfLutTexture;
  }
  if (device_frame_applies_reset(dev)) {
    return backend.brdfLutTexture;
  }

  if (backend.brdfLutTexture != kInvalidDeviceTexture) {
    dev->destroy_texture(backend.brdfLutTexture);
    backend.brdfLutTexture = kInvalidDeviceTexture;
  }

  TextureDesc lutDesc{};
  lutDesc.kind = TextureKind::Tex2D;
  lutDesc.format = kBrdfLutFormats.colors[0];
  lutDesc.width = lutSize;
  lutDesc.height = lutSize;
  lutDesc.filter = TextureFilter::Linear;
  lutDesc.wrap = TextureWrap::ClampEdge;
  const DeviceTextureHandle lutTexture = dev->create_texture(lutDesc);
  if (lutTexture == kInvalidDeviceTexture) {
    return kInvalidDeviceTexture;
  }

  RenderTargetDesc targetDesc{};
  targetDesc.colorCount = 1U;
  targetDesc.colors[0].texture = lutTexture;
  const RenderTargetHandle lutTarget = dev->create_render_target(targetDesc);
  if (lutTarget.value == 0U) {
    dev->destroy_texture(lutTexture);
    return kInvalidDeviceTexture;
  }

  bind_pass_target(dev, lutTarget, {0, 0, lutSize, lutSize},
                   with_formats(kOverwriteColor, kBrdfLutFormats),
                   RenderState{DepthTest::Disabled, true, BlendMode::Disabled,
                               CullMode::None});
  dev->bind_program(backend.environmentBrdfLutProgram);
  dev->draw(backend.emptyGeometry, PrimitiveTopology::Triangles, 0, 3);
  dev->bind_program(kInvalidDeviceProgram);
  restore_scene_state(dev);
  // The LUT render target only exists for this one draw; the texture keeps
  // the baked contents.
  dev->destroy_render_target(lutTarget);

  backend.brdfLutTexture = lutTexture;
  backend.brdfLutSize = lutSize;
  return lutTexture;
}

} // namespace engine::renderer
