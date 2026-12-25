// The GPU time of a frame and of each pass in it, as the render device's own
// timers measured them (RenderDevice::gpu_times). A pass is timed under the
// label in force when it was opened, so what one label reports is everything
// drawn and computed under it, however many passes of the device that took.

#pragma once

#include <cstdint>
#include <span>

namespace engine::renderer {

/// What a pass of the device is for: the render view it serves ("game") and
/// its work there ("bloom"). Both have static storage; in a label being put
/// in force, a null one keeps that part of the label before.
struct GpuPassLabel final {
  const char *view = "frame";
  const char *pass = "other";
};

/// Whether a device's pass times can be read.
enum class GpuTimesState : std::uint8_t {
  /// The device was asked and timed no pass: it has no timers, or times
  /// whole frames only, as Metal's does.
  Unsupported,
  /// The pass timers are off (RenderDevice::time_passes).
  Off,
  /// The pass timers are on and no frame's times are back yet.
  Waiting,
  /// GpuTimes::passes holds measurements.
  Measured,
};

/// What one label's passes, or the whole frame, took in milliseconds.
struct GpuPassTime final {
  GpuPassLabel label{};
  /// In the newest frame measured; 0 when none of them ran in it.
  float lastMs = 0.0F;
  /// Over the last full set of GpuTimes::frames frames, which the newest may
  /// have come after. One they did not run in counts as 0, so the passes'
  /// averages and what ran outside them make the frame's.
  float averageMs = 0.0F;
  float peakMs = 0.0F;
};

/// A device's GPU times. A frame is measured once the device has answered
/// for every pass of it, a few frames after it was drawn.
struct GpuTimes final {
  GpuTimesState state = GpuTimesState::Unsupported;
  /// How many frames the averages and peaks cover; 0 while nothing is
  /// measured, and for good on a device with no timers.
  std::uint32_t frames = 0U;
  /// The whole frame, from its first command to its last, whether or not the
  /// pass timers are on. What its passes leave of it went to uploads and
  /// copies outside them.
  GpuPassTime frame{};
  /// Each label that ran, in the order its passes first did. Valid until the
  /// next present_render_device.
  std::span<const GpuPassTime> passes{};
};

} // namespace engine::renderer
