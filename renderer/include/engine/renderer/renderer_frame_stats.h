// What the renderer counted and timed in one frame: the draws and passes of
// the view that is shown, the Game view or, while that draws no scene, the
// Scene view; and what the device holds and did for all views together.
#pragma once

#include <cstdint>

namespace engine::renderer {

/// Per-frame renderer counters (draws, triangles, pass timings).
struct RendererFrameStats final {
  std::uint32_t drawCalls = 0U;
  std::uint64_t triangleCount = 0U;
  /// The GPU time of the view's passes in the last frame measured
  /// (gpu_profiler.h), the scene's being all its opaque surfaces; 0 for one
  /// that did not run in it, and for all while gpuTimingAvailable is false.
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
  /// The decals the decal pass drew, one draw each, and the time it took.
  std::uint32_t decalDraws = 0U;
  /// The instance sets the G-buffer drew, one indirect draw each, and the
  /// second occlusion phase's draws of what the first set aside, one more
  /// for each set whose camera cull tested the depth pyramid.
  std::uint32_t instanceSetDraws = 0U;
  std::uint32_t instanceSetRevealDraws = 0U;
  /// The camera's culls of instance sets that also tested the view's last
  /// frame of depth (r_instance_occlusion), one per set, and the second
  /// phases that tested what those set aside against this frame's.
  std::uint32_t instanceSetOccludedCulls = 0U;
  std::uint32_t instanceSetReveals = 0U;
  /// The instance sets the directional cascades drew, one indirect draw
  /// per set and cascade.
  std::uint32_t instanceSetShadowDraws = 0U;
  float gpuDecalMs = 0.0F;
  /// False when no pass times are measured, because the device cannot or
  /// nobody asked for them (r_gpu_times), so every gpu*Ms above reads 0
  /// without being a measurement.
  bool gpuTimingAvailable = false;
  /// The textures the device held at the end of the frame, render
  /// targets' included, and their bytes by the engine's account
  /// (DeviceDebugStats); 0 on a device that does not count them.
  std::uint32_t gpuTextures = 0U;
  std::uint64_t gpuTextureBytes = 0U;
  /// The buffers the device held at the end of the frame and the bytes
  /// their GPU storage takes (DeviceDebugStats); 0 on a device that does
  /// not count them.
  std::uint32_t gpuBuffers = 0U;
  std::uint64_t gpuBufferBytes = 0U;
  /// The GPU memory the driver says is in use, and how much of it there is
  /// to use (DeviceDebugStats); both 0 where it does not say.
  std::uint64_t driverMemoryBytes = 0U;
  std::uint64_t driverMemoryBudgetBytes = 0U;
  /// The passes the device's last finished frame opened, the most any
  /// frame has, and how many one frame may (DeviceCaps::maxFramePasses; 0
  /// is no bound).
  std::uint32_t framePasses = 0U;
  std::uint32_t peakFramePasses = 0U;
  std::uint32_t framePassBudget = 0U;
  /// The calls through the device's table its last finished frame made
  /// that the draws pay for (DeviceDebugStats): binds, parameter uploads
  /// and draws; 0 on a device that does not count them.
  std::uint32_t deviceBinds = 0U;
  std::uint32_t deviceParamUploads = 0U;
  std::uint32_t deviceDraws = 0U;
  /// The distinct pipeline keys (pipeline_key.h) the device's last
  /// finished frame drew with (DeviceDebugStats::framePipelines); 0 on a
  /// device that does not count them.
  std::uint32_t devicePipelines = 0U;
  /// The pipelines the device created up to the end of its last finished
  /// frame: those an earlier run had compiled for it, and those compiled in
  /// this one (DeviceDebugStats); 0 on a device that does not count them.
  std::uint32_t pipelinesReused = 0U;
  std::uint32_t pipelinesCompiled = 0U;
};

} // namespace engine::renderer
