// Implements the IBL bake path for the renderer backend: the prefiltered
// specular environment and the diffuse irradiance, which the sky and every
// reflection probe bake through one loop, and the split-sum BRDF LUT.

#include "command_buffer_ibl.h"
#include "pass_target.h"

#include "command_buffer_context.h"
#include "command_buffer_sky.h"
#include "cube_faces.h"
#include "gpu_pass_scope.h"
#include "target_formats.h"

#include <algorithm>
#include <array>
#include <cmath>
#include <cstddef>
#include <cstdint>
#include <cstdio>
#include <cstring>
#include <initializer_list>
#include <vector>

#include "engine/core/cvar.h"
#include "engine/core/logging.h"
#include "engine/core/platform.h"
#include "engine/math/mat4.h"
#include "engine/math/scalar.h"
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

/// How every bake draws: over all of its target, whatever was there.
constexpr RenderState kBakeState{DepthTest::Disabled, true, BlendMode::Disabled,
                                 CullMode::None};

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
         (dev->destroy_texture != nullptr) &&
         (dev->create_render_target != nullptr) &&
         (dev->destroy_render_target != nullptr) &&
         (dev->bind_render_target != nullptr) &&
         (dev->apply_render_state != nullptr) && (dev->draw != nullptr) &&
         (dev->bind_texture_slot != nullptr);
}

/// Draws a new image of `width` by `height` texels with the bound program.
/// The caller owns the image, and restores the scene's state when it is done
/// drawing; the image is invalid, with nothing left behind, when the device
/// refuses it or a target on it.
DeviceTextureHandle draw_new_image(const BackendState &backend,
                                   const RenderDevice *dev,
                                   const TargetFormats &formats, int width,
                                   int height) noexcept {
  TextureDesc desc{};
  desc.kind = TextureKind::Tex2D;
  desc.format = formats.colors[0];
  desc.width = width;
  desc.height = height;
  desc.filter = TextureFilter::Linear;
  desc.wrap = TextureWrap::ClampEdge;
  const DeviceTextureHandle image = dev->create_texture(desc);
  if (image == kInvalidDeviceTexture) {
    return kInvalidDeviceTexture;
  }

  RenderTargetDesc targetDesc{};
  targetDesc.colorCount = 1U;
  targetDesc.colors[0].texture = image;
  targetDesc.firstPassWritesAll = true;
  const RenderTargetHandle target = dev->create_render_target(targetDesc);
  if (target.value == 0U) {
    dev->destroy_texture(image);
    return kInvalidDeviceTexture;
  }

  bind_pass_target(dev, target, {0, 0, width, height},
                   with_formats(kOverwriteColor, formats), kBakeState);
  dev->draw(backend.emptyGeometry, PrimitiveTopology::Triangles, 0, 3);
  // The target only exists for this one draw; the image keeps what it drew.
  release_pass_targets(dev, {&target, 1U});
  return image;
}

/// The planes a bake's face camera sees between: the skybox cube it draws
/// is all that has to fit.
constexpr float kBakeNearPlane = 0.1F;
constexpr float kBakeFarPlane = 10.0F;

/// Texels along a side of a face in the coarse strip. Every texel of a
/// blurred level sums the whole of it, so a bake's cost goes with this
/// number's square. At 16 a small sun lights matt surfaces within a few
/// hundredths of what summing the environment itself would give.
constexpr int kCoarseStripSize = 16;

/// The most texels along a side of a face in the fine strip, which only the
/// few levels past the default ones ask for: the part of it a bake sums
/// grows with the square of its size as well.
constexpr int kFinestStripSize = 128;

/// Destroys `texture` unless it is invalid.
void release_texture(const RenderDevice *dev,
                     DeviceTextureHandle texture) noexcept {
  if ((texture != kInvalidDeviceTexture) && (dev != nullptr) &&
      (dev->destroy_texture != nullptr)) {
    dev->destroy_texture(texture);
  }
}

/// Destroys `cube`'s texture and forgets what it was baked from.
void release_baked_cube(BakedCube &cube) noexcept {
  release_texture(render_device(), cube.texture);
  cube = BakedCube{};
}

/// The roughness of the surfaces level `mip` of `cube` is baked for.
float level_roughness(const BakedCube &cube, int mip) noexcept {
  if (cube.mipLevels <= 1) {
    return cube.firstRoughness;
  }
  const float along =
      static_cast<float>(mip) / static_cast<float>(cube.mipLevels - 1);
  return cube.firstRoughness + ((1.0F - cube.firstRoughness) * along);
}

/// Texels along a side of a face in the fine strip `cube` is baked from: a
/// power of two that makes the narrowest of its lobes nearly three texels
/// wide at least, at half the lobe's height, which is enough for a highlight
/// not to show them. Lobes that wide in the coarse strip ask for no finer
/// one.
int fine_strip_size(const BakedCube &cube) noexcept {
  // A level for mirrors reads the environment itself, not the strips.
  const float roughness =
      level_roughness(cube, (cube.firstRoughness > 0.0F) ? 0 : 1);
  if (roughness <= 0.0F) {
    return kCoarseStripSize;
  }
  constexpr float kTexelsAcross = 2.75F;
  // GGX falls to half its height where the half vector's tangent is 0.6436
  // times the roughness squared; the light turns by twice that angle, to
  // either side.
  const float lobeAngle = 4.0F * 0.6436F * roughness * roughness;
  // A face is a quarter turn wide.
  const float wanted = kTexelsAcross * math::kDetHalfPi / lobeAngle;
  int size = kCoarseStripSize;
  while ((static_cast<float>(size) < wanted) && (size < kFinestStripSize)) {
    size *= 2;
  }
  return size;
}

/// Uploads environment_strips.sh's sizes for a bake of `cube`: the faces of
/// the environment, of its two strips, and of the cube map being drawn,
/// zero when none is.
void set_environment_sizes(const RenderDevice *dev, ShaderParam param,
                           const BakedCube &cube, int drawnFaceSize) noexcept {
  const float sizes[4] = {static_cast<float>(cube.source.faceSize),
                          static_cast<float>(fine_strip_size(cube)),
                          static_cast<float>(kCoarseStripSize),
                          static_cast<float>(drawnFaceSize)};
  dev->set_param_vec4(param, sizes);
}

/// Draws the strips of `cube`'s source, which its bake sums and then lets go
/// of. The caller owns the image; invalid when the device refuses it.
DeviceTextureHandle draw_environment_strips(const BackendState &backend,
                                            const RenderDevice *dev,
                                            const BakedCube &cube) noexcept {
  const EnvironmentBakePrograms &bake = backend.environmentBake;
  dev->bind_program(bake.stripsProgram);
  dev->bind_texture_slot(0U, cube.source.cubemap);
  dev->set_param_i32(bake.stripsEnvironment, 0);
  set_environment_sizes(dev, bake.stripsSize, cube, 0);
  const int fineSize = fine_strip_size(cube);
  const DeviceTextureHandle strips = draw_new_image(
      backend, dev, kBakeFaceFormats,
      fineSize * static_cast<int>(kCubeFaceCount), fineSize + kCoarseStripSize);
  dev->bind_texture_slot(0U, kInvalidDeviceTexture);
  dev->bind_program(kInvalidDeviceProgram);
  return strips;
}

/// Draws the six faces of level `mip` of `cube`, the lobes' program bound.
/// False when the device refuses one of them as a target.
bool draw_baked_level(const BackendState &backend, const RenderDevice *dev,
                      const BakedCube &cube, int mip) noexcept {
  const EnvironmentBakePrograms &bake = backend.environmentBake;
  const int size = cubemap_mip_size(cube.faceSize, mip);
  set_environment_sizes(dev, bake.lobeSize, cube, size);
  dev->set_param_f32(bake.lobeRoughness, level_roughness(cube, mip));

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
    const math::Mat4 view = cube_face_view(math::Vec3{}, face);
    dev->set_param_mat4(bake.lobeView, &view.columns[0].x);
    dev->draw(backend.skyboxGeometry, PrimitiveTopology::Triangles, 0,
              kSkyboxVertexCount);
  }
  release_pass_targets(dev, faceTargets);
  return drawn;
}

/// Draws every level of `cube` from its source and that source's `strips`.
/// False when one could not be drawn.
bool draw_baked_cube(const BackendState &backend, const RenderDevice *dev,
                     DeviceTextureHandle strips,
                     const BakedCube &cube) noexcept {
  const EnvironmentBakePrograms &bake = backend.environmentBake;
  dev->apply_render_state(kBakeState);
  dev->bind_program(bake.lobeProgram);
  dev->bind_texture_slot(0U, cube.source.cubemap);
  dev->set_param_i32(bake.lobeEnvironment, 0);
  dev->bind_texture_slot(1U, strips);
  dev->set_param_i32(bake.lobeStrips, 1);
  const math::Mat4 projection =
      cube_face_projection(kBakeNearPlane, kBakeFarPlane);
  dev->set_param_mat4(bake.lobeProjection, &projection.columns[0].x);

  bool drawn = true;
  for (int mip = 0; drawn && (mip < cube.mipLevels); ++mip) {
    drawn = draw_baked_level(backend, dev, cube, mip);
  }

  dev->bind_texture_slot(1U, kInvalidDeviceTexture);
  dev->bind_texture_slot(0U, kInvalidDeviceTexture);
  dev->bind_program(kInvalidDeviceProgram);
  return drawn;
}

/// Makes `cube` the one `wanted` describes, without a texture, by baking it
/// unless it already is, and returns its texture. Invalid when the bake is
/// unavailable or failed; a failed one leaves `cube` empty and a warning
/// that calls it `name`.
DeviceTextureHandle ensure_baked_cube(const BackendState &backend,
                                      const RenderDevice *dev, BakedCube &cube,
                                      const BakedCube &wanted,
                                      const char *name) noexcept {
  if (!backend.environmentBake.available ||
      (wanted.source.cubemap == kInvalidDeviceTexture) ||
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
  const DeviceTextureHandle strips =
      draw_environment_strips(backend, dev, wanted);
  if (strips != kInvalidDeviceTexture) {
    baked.texture = create_bake_cubemap(dev, wanted.faceSize, wanted.mipLevels);
  }
  const bool drawn = (baked.texture != kInvalidDeviceTexture) &&
                     draw_baked_cube(backend, dev, strips, baked);
  restore_scene_state(dev);
  release_texture(dev, strips);
  if (!drawn) {
    release_texture(dev, baked.texture);
    char message[128] = {};
    std::snprintf(message, sizeof(message),
                  "environment %s bake aborted: the device refused one of its "
                  "textures or render targets",
                  name);
    core::log_message(core::LogLevel::Warning, "renderer", message);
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

void release_environment_bake_programs(EnvironmentBakePrograms &bake) noexcept {
  for (const ShaderProgramHandle shader :
       {bake.stripsShader, bake.lobeShader}) {
    if (shader != kInvalidShaderProgram) {
      destroy_shader_program(shader);
    }
  }
  bake = EnvironmentBakePrograms{};
}

void destroy_environment_bake_resources(BackendState &backend) noexcept {
  release_baked_environment(backend.skyEnvironment);
  release_environment_bake_programs(backend.environmentBake);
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
  return ensure_baked_cube(backend, dev, set.prefiltered, wanted, "prefilter");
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
  // A matt surface takes light in as the roughest one does: by the cosine.
  wanted.firstRoughness = 1.0F;
  return ensure_baked_cube(backend, dev, set.irradiance, wanted, "irradiance");
}

void destroy_brdf_lut_resources(BackendState &backend) noexcept {
  release_texture(render_device(), backend.brdfLutTexture);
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

  const GpuPassScope label(dev, {nullptr, "environment"});
  release_texture(dev, backend.brdfLutTexture);
  dev->bind_program(backend.environmentBrdfLutProgram);
  backend.brdfLutTexture =
      draw_new_image(backend, dev, kBrdfLutFormats, lutSize, lutSize);
  dev->bind_program(kInvalidDeviceProgram);
  restore_scene_state(dev);
  backend.brdfLutSize = lutSize;
  return backend.brdfLutTexture;
}

} // namespace engine::renderer
