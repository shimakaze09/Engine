// Implements the depth pyramid pass declared in depth_pyramid.h: its
// programs' lifecycle, the pyramid texture's size, the reducing
// dispatches, and the occlusion a view's next cull reads from it.

#include "depth_pyramid.h"

#include "command_buffer_flush_internal.h"
#include "command_buffer_init_internal.h"

#include "engine/core/logging.h"

namespace engine::renderer {

namespace {

/// Texels one thread group reduces each way (the shaders' NUM_THREADS).
constexpr std::int32_t kGroupSize = 8;

/// The units the seed samples the depth on and the reduce reads the level
/// above on, and the one both write their level to.
constexpr std::uint32_t kSourceUnit = 0U;
constexpr std::uint32_t kDestinationUnit = 1U;

/// A level's side from the one above's: half, but never below 1.
std::int32_t half(std::int32_t side) noexcept {
  return (side > 1) ? (side / 2) : 1;
}

std::uint32_t groups(std::int32_t texels) noexcept {
  return static_cast<std::uint32_t>((texels + kGroupSize - 1) / kGroupSize);
}

/// u_pyramidSize for a pass from a `from`-sized source to a `to`-sized
/// level.
void set_size(const RenderDevice *dev, ShaderParam param, std::int32_t fromX,
              std::int32_t fromY, std::int32_t toX, std::int32_t toY) noexcept {
  const float size[4] = {static_cast<float>(fromX), static_cast<float>(fromY),
                         static_cast<float>(toX), static_cast<float>(toY)};
  dev->set_param_vec4(param, size);
}

void unbind(const RenderDevice *dev) noexcept {
  dev->bind_storage_image(kSourceUnit, kInvalidDeviceTexture, 0,
                          StorageAccess::Read);
  dev->bind_storage_image(kDestinationUnit, kInvalidDeviceTexture, 0,
                          StorageAccess::Read);
}

} // namespace

bool resolve_depth_pyramid_pass(DepthPyramidProgram &program,
                                const RenderDevice *dev) noexcept {
  program.available = false;
  program.seed = shader_device_program(program.seedShader);
  program.reduce = shader_device_program(program.reduceShader);
  if ((dev == nullptr) || !dev->caps.compute ||
      (program.seed == kInvalidDeviceProgram) ||
      (program.reduce == kInvalidDeviceProgram)) {
    return false;
  }
  bool ok = true;
  program.seedDepth = required_param(&ok, dev, program.seed, "s_depth");
  program.seedSize = required_param(&ok, dev, program.seed, "u_pyramidSize");
  program.reduceSize =
      required_param(&ok, dev, program.reduce, "u_pyramidSize");
  program.available = ok;
  return ok;
}

bool init_depth_pyramid_pass(DepthPyramidProgram &program,
                             const RenderDevice *dev) noexcept {
  if ((dev != nullptr) && dev->caps.compute) {
    program.seedShader =
        load_configured_compute_program("depth_pyramid_seed.comp");
    program.reduceShader =
        load_configured_compute_program("depth_pyramid_reduce.comp");
  }
  if (!resolve_depth_pyramid_pass(program, dev)) {
    core::log_message(core::LogLevel::Warning, "renderer",
                      "depth pyramid: no compute or its programs are "
                      "unavailable; instance sets cull by frustum only");
  }
  return program.available;
}

void release_depth_pyramid_pass(DepthPyramidProgram &program,
                                const RenderDevice *) noexcept {
  for (const ShaderProgramHandle shader :
       {program.seedShader, program.reduceShader}) {
    if (shader != kInvalidShaderProgram) {
      destroy_shader_program(shader);
    }
  }
  program = DepthPyramidProgram{};
}

std::int32_t depth_pyramid_base(std::int32_t side) noexcept {
  std::int32_t base = (side > 0) ? 1 : 0;
  while ((base > 0) && (base <= side / 2)) {
    base *= 2;
  }
  return base;
}

std::int32_t depth_pyramid_levels(std::int32_t width,
                                  std::int32_t height) noexcept {
  std::int32_t x = depth_pyramid_base(width);
  std::int32_t y = depth_pyramid_base(height);
  if ((x == 0) || (y == 0)) {
    return 0;
  }
  std::int32_t levels = 1;
  while ((x > 1) || (y > 1)) {
    x = half(x);
    y = half(y);
    ++levels;
  }
  return levels;
}

void release_depth_pyramid(DepthPyramid &pyramid,
                           const RenderDevice *dev) noexcept {
  if (pyramid.texture != kInvalidDeviceTexture) {
    dev->destroy_texture(pyramid.texture);
  }
  pyramid = DepthPyramid{};
}

bool ensure_depth_pyramid(DepthPyramid &pyramid, const RenderDevice *dev,
                          std::int32_t width, std::int32_t height) noexcept {
  if ((pyramid.texture != kInvalidDeviceTexture) &&
      (pyramid.depthWidth == width) && (pyramid.depthHeight == height)) {
    return true;
  }
  release_depth_pyramid(pyramid, dev);
  const std::int32_t levels = depth_pyramid_levels(width, height);
  if (levels == 0) {
    return false;
  }
  TextureDesc desc{};
  desc.format = TextureFormat::R32F;
  desc.width = depth_pyramid_base(width);
  desc.height = depth_pyramid_base(height);
  desc.mipLevels = levels;
  desc.filter = TextureFilter::Nearest;
  desc.pixelData = TexelData::F32;
  desc.storage = true;
  pyramid.texture = dev->create_texture(desc);
  if (pyramid.texture == kInvalidDeviceTexture) {
    return false;
  }
  pyramid.width = desc.width;
  pyramid.height = desc.height;
  pyramid.depthWidth = width;
  pyramid.depthHeight = height;
  pyramid.levels = levels;
  return true;
}

bool record_depth_pyramid(const RenderDevice *dev,
                          const DepthPyramidProgram &program,
                          const DepthPyramid &pyramid,
                          DeviceTextureHandle depth) noexcept {
  if (!program.available || (pyramid.texture == kInvalidDeviceTexture) ||
      (depth == kInvalidDeviceTexture)) {
    return false;
  }
  std::int32_t fromX = pyramid.depthWidth;
  std::int32_t fromY = pyramid.depthHeight;
  std::int32_t toX = pyramid.width;
  std::int32_t toY = pyramid.height;
  dev->bind_program(program.seed);
  dev->bind_texture_slot(kSourceUnit, depth);
  dev->set_param_i32(program.seedDepth, static_cast<std::int32_t>(kSourceUnit));
  dev->bind_storage_image(kDestinationUnit, pyramid.texture, 0,
                          StorageAccess::Write);
  set_size(dev, program.seedSize, fromX, fromY, toX, toY);
  dev->dispatch(groups(toX), groups(toY), 1U);
  dev->bind_texture_slot(kSourceUnit, kInvalidDeviceTexture);
  dev->bind_program(program.reduce);
  for (std::int32_t level = 1; level < pyramid.levels; ++level) {
    fromX = toX;
    fromY = toY;
    toX = half(fromX);
    toY = half(fromY);
    dev->bind_storage_image(kSourceUnit, pyramid.texture, level - 1,
                            StorageAccess::Read);
    dev->bind_storage_image(kDestinationUnit, pyramid.texture, level,
                            StorageAccess::Write);
    set_size(dev, program.reduceSize, fromX, fromY, toX, toY);
    dev->dispatch(groups(toX), groups(toY), 1U);
  }
  unbind(dev);
  dev->bind_program(kInvalidDeviceProgram);
  return true;
}

void release_depth_pyramid_view(DepthPyramidView &view,
                                const RenderDevice *dev) noexcept {
  release_depth_pyramid(view.pyramid, dev);
  view = DepthPyramidView{};
}

bool depth_pyramid_wanted(const FrameFlushContext &ctx) noexcept {
  return ctx.backend.cvars.instanceOcclusion.get_bool(false);
}

void flush_depth_pyramid_pass(FrameFlushContext &ctx,
                              const DepthPyramidProgram &program,
                              DepthPyramidView &view) noexcept {
  view.built = false;
  if (!ensure_depth_pyramid(view.pyramid, ctx.dev, ctx.drawableWidth,
                            ctx.drawableHeight) ||
      !record_depth_pyramid(ctx.dev, program, view.pyramid,
                            pass_resource_texture(current_scene_depth(ctx)))) {
    return;
  }
  view.viewProjection = ctx.unjitteredViewProjection;
  view.builtFrame = ctx.backend.view().renderedFrames;
  view.built = true;
}

bool depth_pyramid_occlusion(const DepthPyramidView &view, std::uint64_t frame,
                             const RenderDevice &dev,
                             InstanceOcclusion *out) noexcept {
  if (!view.built || (view.builtFrame + 1U != frame)) {
    return false;
  }
  out->pyramid = view.pyramid.texture;
  out->levels = view.pyramid.levels;
  out->width = view.pyramid.width;
  out->height = view.pyramid.height;
  out->viewProjection = view.viewProjection;
  out->depthZeroToOne = dev.caps.depthZeroToOne;
  out->originBottomLeft = dev.caps.textureOriginBottomLeft;
  return true;
}

} // namespace engine::renderer
