// Labels the passes a block of renderer code opens: what a graphics
// debugger's capture calls them, and what the device counts their GPU time
// under (RenderDevice::label_passes).

#pragma once

#include "engine/renderer/render_device.h"

namespace engine::renderer {

/// Puts `label` in force on `dev` until the next call or the frame's end, and
/// returns the one it replaces. Does nothing without a device that takes
/// labels.
inline GpuPassLabel label_device_passes(const RenderDevice *dev,
                                        const GpuPassLabel &label) noexcept {
  return ((dev != nullptr) && (dev->label_passes != nullptr))
             ? dev->label_passes(label)
             : GpuPassLabel{};
}

/// Puts a label in force on a device for the enclosing block, then the one
/// before it back.
class GpuPassScope final {
public:
  /// `dev` may be null, and outlives the scope.
  GpuPassScope(const RenderDevice *dev, const GpuPassLabel &label) noexcept
      : m_dev(dev), m_outer(label_device_passes(dev, label)) {}
  ~GpuPassScope() noexcept {
    static_cast<void>(label_device_passes(m_dev, m_outer));
  }
  GpuPassScope(const GpuPassScope &) = delete;
  GpuPassScope &operator=(const GpuPassScope &) = delete;

private:
  const RenderDevice *m_dev;
  GpuPassLabel m_outer;
};

} // namespace engine::renderer
