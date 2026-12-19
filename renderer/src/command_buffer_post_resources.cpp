// Implements size-tracked GPU resources for the renderer post-processing
// passes: the bloom and luminance mip chains plus SSAO sampling data.
// Split out of command_buffer.cpp (REVIEW_FINDINGS A1).

#include "command_buffer_post_resources.h"

#include "command_buffer_context.h"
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
#include "engine/math/transform.h"
#include "engine/renderer/camera.h"
#include "engine/renderer/device_conventions.h"
#include "engine/renderer/gpu_profiler.h"
#include "engine/renderer/light_culling.h"
#include "engine/renderer/mesh_loader.h"
#include "engine/renderer/pass_resources.h"
#include "engine/renderer/post_process_stack.h"
#include "engine/renderer/render_device.h"
#include "engine/renderer/shader_system.h"
#include "engine/renderer/shadow_map.h"
#include "engine/renderer/texture_loader.h"

namespace engine::renderer {

TextureDesc post_chain_texture_desc(int w, int h) noexcept {
  TextureDesc desc{};
  desc.kind = TextureKind::Tex2D;
  desc.format = kPostChainFormats.colors[0];
  desc.width = w;
  desc.height = h;
  desc.filter = TextureFilter::Linear;
  desc.wrap = TextureWrap::ClampEdge;
  return desc;
}

/// RGBA16F post-chain texture with the loader-default linear sampling.
DeviceTextureHandle create_post_chain_texture(const RenderDevice *dev, int w,
                                              int h) noexcept {
  if ((dev == nullptr) || (dev->create_texture == nullptr)) {
    return kInvalidDeviceTexture;
  }
  return dev->create_texture(post_chain_texture_desc(w, h));
}

/// Color-only render target over one post-chain texture.
RenderTargetHandle create_post_chain_target(const RenderDevice *dev,
                                            DeviceTextureHandle color) noexcept {
  if ((dev == nullptr) || (dev->create_render_target == nullptr) ||
      (color == kInvalidDeviceTexture)) {
    return RenderTargetHandle{};
  }
  RenderTargetDesc desc{};
  desc.colorCount = 1U;
  desc.colors[0].texture = color;
  return dev->create_render_target(desc);
}

void release_bloom_targets(BloomViewTargets &chain,
                           const RenderDevice *dev) noexcept {
  for (int i = 0; (dev != nullptr) && (i < kBloomMaxLevels); ++i) {
    if (chain.targets[i].value != 0U) {
      dev->destroy_render_target(chain.targets[i]);
    }
    if (chain.textures[i] != kInvalidDeviceTexture) {
      dev->destroy_texture(chain.textures[i]);
    }
  }
  chain = BloomViewTargets{};
}

bool ensure_bloom_targets(BloomViewTargets &chain, const RenderDevice *dev,
                          int width, int height) noexcept {
  if ((chain.allocatedWidth == width) && (chain.allocatedHeight == height)) {
    return chain.targets[0].value != 0U;
  }
  release_bloom_targets(chain, dev);
  if (dev == nullptr) {
    return false;
  }
  const BloomChainLayout layout = bloom_chain_layout(width, height);
  bool complete = true;
  for (int i = 0; complete && (i < layout.levelCount); ++i) {
    chain.widths[i] = layout.widths[i];
    chain.heights[i] = layout.heights[i];
    chain.textures[i] =
        create_post_chain_texture(dev, layout.widths[i], layout.heights[i]);
    chain.targets[i] = create_post_chain_target(dev, chain.textures[i]);
    complete = chain.targets[i].value != 0U;
  }
  chain.levelCount = complete ? layout.levelCount : 0;
  if (!complete) {
    release_bloom_targets(chain, dev);
    core::log_message(core::LogLevel::Error, "renderer",
                      "bloom mip chain creation failed; bloom stays off "
                      "until the drawable size changes");
  }
  chain.allocatedWidth = width;
  chain.allocatedHeight = height;
  return complete;
}

void release_auto_exposure_targets(AutoExposureViewTargets &targets,
                                   const RenderDevice *dev) noexcept {
  for (int i = 0; (dev != nullptr) && (i < kLuminanceMipLevels); ++i) {
    if (targets.mipTargets[i].value != 0U) {
      dev->destroy_render_target(targets.mipTargets[i]);
    }
    if (targets.mips[i] != kInvalidDeviceTexture) {
      dev->destroy_texture(targets.mips[i]);
    }
  }
  for (int i = 0; (dev != nullptr) && (i < 2); ++i) {
    if (targets.exposureTargets[i].value != 0U) {
      dev->destroy_render_target(targets.exposureTargets[i]);
    }
    if (targets.exposures[i] != kInvalidDeviceTexture) {
      dev->destroy_texture(targets.exposures[i]);
    }
  }
  targets = AutoExposureViewTargets{};
}

bool ensure_auto_exposure_targets(AutoExposureViewTargets &targets,
                                  const RenderDevice *dev, int width,
                                  int height) noexcept {
  if ((targets.allocatedWidth == width) &&
      (targets.allocatedHeight == height)) {
    return targets.mipTargets[0].value != 0U;
  }
  release_auto_exposure_targets(targets, dev);
  if (dev == nullptr) {
    return false;
  }
  int w = width / 2;
  int h = height / 2;
  bool complete = true;
  for (int i = 0; complete && (i < kLuminanceMipLevels); ++i) {
    w = std::max(w, 1);
    h = std::max(h, 1);
    targets.widths[i] = w;
    targets.heights[i] = h;
    targets.mips[i] = create_post_chain_texture(dev, w, h);
    targets.mipTargets[i] = create_post_chain_target(dev, targets.mips[i]);
    complete = targets.mipTargets[i].value != 0U;
    w /= 2;
    h /= 2;
  }
  for (int i = 0; complete && (i < 2); ++i) {
    targets.exposures[i] = create_post_chain_texture(dev, 1, 1);
    targets.exposureTargets[i] =
        create_post_chain_target(dev, targets.exposures[i]);
    complete = targets.exposureTargets[i].value != 0U;
  }
  if (!complete) {
    release_auto_exposure_targets(targets, dev);
    core::log_message(core::LogLevel::Error, "renderer",
                      "luminance mip chain creation failed; auto exposure "
                      "stays off until the drawable size changes");
  }
  targets.allocatedWidth = width;
  targets.allocatedHeight = height;
  return complete;
}

void generate_ssao_kernel(float *kernel, int count) noexcept {
  unsigned int seed = 12345U;
  auto nextFloat = [&seed]() -> float {
    seed = seed * 1103515245U + 12345U;
    return static_cast<float>((seed >> 16) & 0x7FFF) / 32767.0F;
  };
  for (int i = 0; i < count; ++i) {
    float x = nextFloat() * 2.0F - 1.0F;
    float y = nextFloat() * 2.0F - 1.0F;
    float z = nextFloat();
    float len = std::sqrt(x * x + y * y + z * z);
    if (len < 0.001F) {
      x = 0.0F;
      y = 0.0F;
      z = 1.0F;
      len = 1.0F;
    }
    x /= len;
    y /= len;
    z /= len;
    float scale = static_cast<float>(i) / static_cast<float>(count);
    scale = 0.1F + 0.9F * scale * scale;
    kernel[i * 3 + 0] = x * scale;
    kernel[i * 3 + 1] = y * scale;
    kernel[i * 3 + 2] = z * scale;
  }
}

DeviceTextureHandle
create_ssao_noise_texture(const RenderDevice *dev) noexcept {
  float noise[16 * 4] = {};
  unsigned int seed = 54321U;
  auto nextFloat = [&seed]() -> float {
    seed = seed * 1103515245U + 12345U;
    return static_cast<float>((seed >> 16) & 0x7FFF) / 32767.0F;
  };
  for (int i = 0; i < 16; ++i) {
    noise[i * 4 + 0] = nextFloat() * 2.0F - 1.0F;
    noise[i * 4 + 1] = nextFloat() * 2.0F - 1.0F;
    noise[i * 4 + 2] = 0.0F;
    noise[i * 4 + 3] = 0.0F;
  }
  if ((dev == nullptr) || (dev->create_texture == nullptr)) {
    return kInvalidDeviceTexture;
  }
  TextureDesc desc{};
  desc.kind = TextureKind::Tex2D;
  desc.format = TextureFormat::RGBA16F;
  desc.width = 4;
  desc.height = 4;
  desc.filter = TextureFilter::Linear;
  // The one post-chain texture that has to repeat: the SSAO pass tiles
  // these sixteen rotation vectors across the screen, sampling at
  // uv * (drawable / 4), so that neighbouring pixels turn the kernel
  // differently and the blur averages the pattern out. Clamped, every
  // pixel past the first four reads the same edge texel and the whole
  // screen shares one kernel orientation.
  desc.wrap = TextureWrap::Repeat;
  desc.pixelData = TexelData::F32;
  desc.pixels = noise;
  return dev->create_texture(desc);
}

} // namespace engine::renderer
