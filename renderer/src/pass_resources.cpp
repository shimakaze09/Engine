// Implements pass resources behavior for the Engine renderer system.

#include "engine/renderer/pass_resources.h"

#include <array>
#include <cstddef>
#include <cstdint>

#include "engine/core/logging.h"
#include "engine/renderer/render_device.h"

namespace engine::renderer {

namespace {

// Resource slot 1 = scene color (RGBA16F).
// Resource slot 2 = scene depth (DEPTH24).
// Resource slot 3 = final color (back buffer — no GPU texture needed).
constexpr std::uint32_t kSceneColorSlot = 1U;
constexpr std::uint32_t kSceneDepthSlot = 2U;
constexpr std::uint32_t kFinalColorSlot = 3U;
constexpr std::uint32_t kGBufferAlbedoSlot = 4U;
constexpr std::uint32_t kGBufferNormalSlot = 5U;
constexpr std::uint32_t kGBufferEmissiveSlot = 6U;
constexpr std::uint32_t kGBufferDepthSlot = 7U;
constexpr std::uint32_t kSsaoTextureSlot = 8U;
constexpr std::uint32_t kSsaoBlurTextureSlot = 9U;
/// A resource id is its slot plus kViewStride times its view, so an id
/// names the view whose target it is.
constexpr std::uint32_t kViewStride = 16U;

struct PassResourceState final {
  bool initialized = false;
  int width = 0;
  int height = 0;

  DeviceTextureHandle sceneColorTexture{};
  DeviceTextureHandle sceneDepthTexture{};
  RenderTargetHandle sceneTarget{};

  DeviceTextureHandle finalColorTexture{};
  RenderTargetHandle finalTarget{};
  /// The final colour is drawn into the G-buffer's albedo texture, which
  /// is released with the G-buffer (PassResourceSharing).
  bool finalShared = false;

  // G-Buffer textures (deferred path).
  DeviceTextureHandle gbufferAlbedoTex{};   // RGBA8 — albedo.rgb + metallic.a
  DeviceTextureHandle gbufferNormalTex{};   // RGBA16F — normal.xyz+roughness.a
  DeviceTextureHandle gbufferEmissiveTex{}; // RGBA8 — emissive.rgb + AO.a
  DeviceTextureHandle gbufferDepthTex{};    // DEPTH24
  RenderTargetHandle gbufferTarget{};

  // SSAO textures.
  DeviceTextureHandle ssaoTex{};     // R32F — raw AO
  RenderTargetHandle ssaoTarget{};
  DeviceTextureHandle ssaoBlurTex{}; // R32F — blurred AO
  RenderTargetHandle ssaoBlurTarget{};

  PassResources resources{};
};

std::array<PassResourceState, kMaxRenderViews> g_states{};

/// The state an id belongs to, and the id's slot; null for an id outside
/// every view.
PassResourceState *state_for(PassResourceId resource,
                             std::uint32_t *outSlot) noexcept {
  const std::uint32_t view = resource.id / kViewStride;
  if ((resource.id == 0U) || (view >= kMaxRenderViews)) {
    return nullptr;
  }
  *outSlot = resource.id % kViewStride;
  return &g_states[view];
}

/// Destroys or releases the requested object, handle, or resource for gpu resources.
void destroy_gpu_resources(PassResourceState &state) noexcept {
  const RenderDevice *dev = render_device();
  if ((dev == nullptr) || (dev->destroy_texture == nullptr) ||
      (dev->destroy_render_target == nullptr)) {
    return;
  }

  const auto destroyTarget = [dev](RenderTargetHandle &target) noexcept {
    if (target.value != 0U) {
      dev->destroy_render_target(target);
      target = RenderTargetHandle{};
    }
  };
  const auto destroyTexture = [dev](DeviceTextureHandle &texture) noexcept {
    if (texture != kInvalidDeviceTexture) {
      dev->destroy_texture(texture);
      texture = kInvalidDeviceTexture;
    }
  };

  // Every target before any texture: the final target may hold the
  // G-buffer's albedo texture (finalShared).
  destroyTarget(state.ssaoBlurTarget);
  destroyTarget(state.ssaoTarget);
  destroyTarget(state.gbufferTarget);
  destroyTarget(state.finalTarget);
  destroyTarget(state.sceneTarget);

  destroyTexture(state.ssaoBlurTex);
  destroyTexture(state.ssaoTex);
  destroyTexture(state.gbufferDepthTex);
  destroyTexture(state.gbufferEmissiveTex);
  destroyTexture(state.gbufferNormalTex);
  destroyTexture(state.gbufferAlbedoTex);
  if (!state.finalShared) {
    destroyTexture(state.finalColorTexture);
  }
  destroyTexture(state.sceneColorTexture);
  destroyTexture(state.sceneDepthTexture);
}

bool fail_create(PassResourceState &state, const char *message) noexcept {
  core::log_message(core::LogLevel::Error, "pass_resources", message);
  destroy_gpu_resources(state);
  state = PassResourceState{};
  return false;
}

/// One of the view's textures, `width` x `height` in `format`. Render
/// targets are single-level: only mip 0 is ever rendered, so a generated
/// chain would hold stale data forever. Every consumer samples them 1:1
/// with linear filtering, but R32F and depth: exact fetches and
/// comparisons, and WebGL2 treats those formats with linear filtering as
/// incomplete (all-zero samples), so they stay point-sampled.
DeviceTextureHandle make_texture(const RenderDevice *dev, int width, int height,
                                 TextureFormat format) noexcept {
  TextureDesc desc{};
  desc.kind = TextureKind::Tex2D;
  desc.format = format;
  desc.width = static_cast<std::int32_t>(width);
  desc.height = static_cast<std::int32_t>(height);
  const bool pointSampled =
      (format == TextureFormat::R32F) || (format == TextureFormat::Depth24);
  desc.filter = pointSampled ? TextureFilter::Nearest : TextureFilter::Linear;
  desc.wrap = TextureWrap::ClampEdge;
  return dev->create_texture(desc);
}

RenderTargetHandle make_color_target(const RenderDevice *dev,
                                     DeviceTextureHandle color,
                                     DeviceTextureHandle depth) noexcept {
  RenderTargetDesc desc{};
  desc.colorCount = 1U;
  desc.colors[0].texture = color;
  desc.depth.texture = depth;
  return dev->create_render_target(desc);
}

/// The scene's RGBA16F colour and DEPTH24 depth and their target; the
/// message of what failed, or null.
const char *create_scene(PassResourceState &next,
                         const RenderDevice *dev) noexcept {
  next.sceneColorTexture =
      make_texture(dev, next.width, next.height, TextureFormat::RGBA16F);
  if (next.sceneColorTexture == kInvalidDeviceTexture) {
    return "failed to create scene color texture";
  }
  next.sceneDepthTexture =
      make_texture(dev, next.width, next.height, TextureFormat::Depth24);
  if (next.sceneDepthTexture == kInvalidDeviceTexture) {
    return "failed to create scene depth texture";
  }
  next.sceneTarget =
      make_color_target(dev, next.sceneColorTexture, next.sceneDepthTexture);
  return (next.sceneTarget.value == 0U) ? "failed to create scene render target"
                                        : nullptr;
}

/// The G-buffer: RT0 albedo RGBA8, RT1 normals and roughness RGBA16F, RT2
/// emissive and AO, and DEPTH24, bound as one MRT target; the message of
/// what failed, or null.
const char *create_gbuffer(PassResourceState &next,
                           const RenderDevice *dev) noexcept {
  next.gbufferAlbedoTex =
      make_texture(dev, next.width, next.height, TextureFormat::RGBA8);
  if (next.gbufferAlbedoTex == kInvalidDeviceTexture) {
    return "failed to create G-Buffer albedo texture";
  }
  next.gbufferNormalTex =
      make_texture(dev, next.width, next.height, TextureFormat::RGBA16F);
  if (next.gbufferNormalTex == kInvalidDeviceTexture) {
    return "failed to create G-Buffer normal texture";
  }
  // HDR, as the forward path's scene target is: emission above 1 is what
  // bloom picks up, and an 8-bit target would clamp it on every deferred
  // surface while the same material glows when forward-shaded.
  next.gbufferEmissiveTex =
      make_texture(dev, next.width, next.height, TextureFormat::RGBA16F);
  if (next.gbufferEmissiveTex == kInvalidDeviceTexture) {
    return "failed to create G-Buffer emissive texture";
  }
  next.gbufferDepthTex =
      make_texture(dev, next.width, next.height, TextureFormat::Depth24);
  if (next.gbufferDepthTex == kInvalidDeviceTexture) {
    return "failed to create G-Buffer depth texture";
  }
  RenderTargetDesc desc{};
  desc.colorCount = 3U;
  desc.colors[0].texture = next.gbufferAlbedoTex;
  desc.colors[1].texture = next.gbufferNormalTex;
  desc.colors[2].texture = next.gbufferEmissiveTex;
  desc.depth.texture = next.gbufferDepthTex;
  next.gbufferTarget = dev->create_render_target(desc);
  return (next.gbufferTarget.value == 0U)
             ? "failed to create G-Buffer render target"
             : nullptr;
}

/// The final colour, RGBA8 LDR, the tonemapped view without depth: a
/// texture of its own, or the G-buffer's albedo when `shareAlbedo`. The
/// message of what failed, or null.
const char *create_final(PassResourceState &next, const RenderDevice *dev,
                         bool shareAlbedo) noexcept {
  next.finalShared = shareAlbedo;
  next.finalColorTexture =
      shareAlbedo
          ? next.gbufferAlbedoTex
          : make_texture(dev, next.width, next.height, TextureFormat::RGBA8);
  if (next.finalColorTexture == kInvalidDeviceTexture) {
    return "failed to create final color texture";
  }
  next.finalTarget =
      make_color_target(dev, next.finalColorTexture, kInvalidDeviceTexture);
  return (next.finalTarget.value == 0U) ? "failed to create final render target"
                                        : nullptr;
}

/// The raw and the blurred ambient occlusion, R32F, and their targets; the
/// message of what failed, or null.
const char *create_ssao(PassResourceState &next,
                        const RenderDevice *dev) noexcept {
  next.ssaoTex =
      make_texture(dev, next.width, next.height, TextureFormat::R32F);
  if (next.ssaoTex == kInvalidDeviceTexture) {
    return "failed to create SSAO texture";
  }
  next.ssaoTarget = make_color_target(dev, next.ssaoTex, kInvalidDeviceTexture);
  if (next.ssaoTarget.value == 0U) {
    return "failed to create SSAO render target";
  }
  next.ssaoBlurTex =
      make_texture(dev, next.width, next.height, TextureFormat::R32F);
  if (next.ssaoBlurTex == kInvalidDeviceTexture) {
    return "failed to create SSAO blur texture";
  }
  next.ssaoBlurTarget =
      make_color_target(dev, next.ssaoBlurTex, kInvalidDeviceTexture);
  return (next.ssaoBlurTarget.value == 0U)
             ? "failed to create SSAO blur render target"
             : nullptr;
}

/// Names each of the view's targets by its slot and `view`.
void assign_resource_ids(PassResources &resources, std::size_t view) noexcept {
  const auto id = [view](std::uint32_t slot) noexcept {
    return PassResourceId{slot +
                          (static_cast<std::uint32_t>(view) * kViewStride)};
  };
  resources.sceneColor = id(kSceneColorSlot);
  resources.sceneDepth = id(kSceneDepthSlot);
  resources.finalColor = id(kFinalColorSlot);
  resources.gbufferAlbedo = id(kGBufferAlbedoSlot);
  resources.gbufferNormal = id(kGBufferNormalSlot);
  resources.gbufferEmissive = id(kGBufferEmissiveSlot);
  resources.gbufferDepth = id(kGBufferDepthSlot);
  resources.ssaoTexture = id(kSsaoTextureSlot);
  resources.ssaoBlurTexture = id(kSsaoBlurTextureSlot);
}

/// Creates every target of `view` at `width` x `height`, sharing what
/// `sharing` allows; on failure, logs it, releases what was created and
/// leaves `*outState` untouched.
bool create_gpu_resources(PassResourceState *outState, std::size_t view,
                          int width, int height,
                          PassResourceSharing sharing) noexcept {
  if (outState == nullptr) {
    return false;
  }
  const RenderDevice *dev = render_device();
  if ((dev == nullptr) || (dev->create_texture == nullptr) ||
      (dev->create_render_target == nullptr)) {
    return false;
  }
  PassResourceState next{};
  next.width = width;
  next.height = height;
  const char *failure = create_scene(next, dev);
  if (failure == nullptr) {
    failure = create_gbuffer(next, dev);
  }
  if (failure == nullptr) {
    failure = create_final(next, dev, sharing.finalColorInGBufferAlbedo);
  }
  if (failure == nullptr) {
    failure = create_ssao(next, dev);
  }
  if (failure != nullptr) {
    return fail_create(next, failure);
  }
  assign_resource_ids(next.resources, view);
  next.initialized = true;
  *outState = next;
  return true;
}

} // namespace

/// Initializes the owning system for pass resources.
bool initialize_pass_resources(int width, int height, std::size_t view,
                               PassResourceSharing sharing) noexcept {
  if (view >= kMaxRenderViews) {
    return false;
  }
  PassResourceState &state = g_states[view];
  if (state.initialized) {
    return true;
  }

  if ((width <= 0) || (height <= 0)) {
    return false;
  }

  PassResourceState next{};
  if (!create_gpu_resources(&next, view, width, height, sharing)) {
    return false;
  }

  state = next;
  return true;
}

/// Shuts down the owning system for pass resources: every view's targets.
void shutdown_pass_resources() noexcept {
  for (PassResourceState &state : g_states) {
    if (!state.initialized) {
      continue;
    }
    if (render_device() == nullptr) {
      core::log_message(core::LogLevel::Error, "pass_resources",
                        "shutdown without a render device leaks GPU targets");
    }
    destroy_gpu_resources(state);
    state = PassResourceState{};
  }
}

bool resize_pass_resources(int width, int height, std::size_t view,
                           PassResourceSharing sharing) noexcept {
  if (view >= kMaxRenderViews) {
    return false;
  }
  PassResourceState &state = g_states[view];
  if (!state.initialized) {
    return false;
  }

  if ((width <= 0) || (height <= 0)) {
    return false;
  }

  if ((width == state.width) && (height == state.height)) {
    return true;
  }

  PassResourceState next{};
  if (!create_gpu_resources(&next, view, width, height, sharing)) {
    core::log_message(core::LogLevel::Error, "pass_resources",
                      "failed to recreate pass resources on resize — "
                      "keeping previous targets");
    return false;
  }

  destroy_gpu_resources(state);
  state = next;
  return true;
}

const PassResources &get_pass_resources(std::size_t view) noexcept {
  static const PassResources kNone{};
  return (view < kMaxRenderViews) ? g_states[view].resources : kNone;
}

DeviceTextureHandle pass_resource_texture(PassResourceId resource) noexcept {
  std::uint32_t slot = 0U;
  const PassResourceState *state = state_for(resource, &slot);
  if (state == nullptr) {
    return kInvalidDeviceTexture;
  }
  switch (slot) {
  case kSceneColorSlot:
    return state->sceneColorTexture;
  case kSceneDepthSlot:
    return state->sceneDepthTexture;
  case kFinalColorSlot:
    return state->finalColorTexture;
  case kGBufferAlbedoSlot:
    return state->gbufferAlbedoTex;
  case kGBufferNormalSlot:
    return state->gbufferNormalTex;
  case kGBufferEmissiveSlot:
    return state->gbufferEmissiveTex;
  case kGBufferDepthSlot:
    return state->gbufferDepthTex;
  case kSsaoTextureSlot:
    return state->ssaoTex;
  case kSsaoBlurTextureSlot:
    return state->ssaoBlurTex;
  default:
    return kInvalidDeviceTexture;
  }
}

RenderTargetHandle
pass_resource_target(PassResourceId colorAttachment) noexcept {
  std::uint32_t slot = 0U;
  const PassResourceState *state = state_for(colorAttachment, &slot);
  if (state == nullptr) {
    return RenderTargetHandle{};
  }
  switch (slot) {
  case kSceneColorSlot:
    return state->sceneTarget;
  case kFinalColorSlot:
    return state->finalTarget;
  case kGBufferAlbedoSlot:
    return state->gbufferTarget;
  case kSsaoTextureSlot:
    return state->ssaoTarget;
  case kSsaoBlurTextureSlot:
    return state->ssaoBlurTarget;
  default:
    return RenderTargetHandle{};
  }
}

} // namespace engine::renderer
