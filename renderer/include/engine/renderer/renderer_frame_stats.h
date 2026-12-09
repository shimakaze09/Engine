// What the renderer counted and timed in one frame.
#pragma once

#include <cstdint>

namespace engine::renderer {

/// Per-frame renderer counters (draws, triangles, pass timings).
struct RendererFrameStats final {
  std::uint32_t drawCalls = 0U;
  std::uint64_t triangleCount = 0U;
  float gpuSceneMs = 0.0F;
  float gpuTonemapMs = 0.0F;
  float gpuGBufferMs = 0.0F;
  float gpuDeferredLightMs = 0.0F;
  float gpuBloomMs = 0.0F;
  float gpuSsaoMs = 0.0F;
  float gpuShadowMapMs = 0.0F;
  float gpuSpotShadowMs = 0.0F;
  float gpuPointShadowMs = 0.0F;
  float gpuAutoExposureMs = 0.0F;
  /// False when the device cannot measure pass times, so every gpu*Ms
  /// above reads 0 without being a measurement.
  bool gpuTimingAvailable = false;
};

} // namespace engine::renderer
