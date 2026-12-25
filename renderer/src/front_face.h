// Declares FrontFaceScope, through which a pass draws a mirrored mesh. A
// model matrix that mirrors turns the mesh's triangles the other way round on
// screen, so the device is told for that one draw which way its front faces
// wind, and the pass's CullMode goes on leaving out the sides it names.

#pragma once

#include "engine/renderer/render_device.h"

namespace engine::renderer {

/// Has the device take clockwise triangles as front faces while it lives, when
/// `mirrored`, and counter-clockwise ones again after. Does nothing for a mesh
/// that is not mirrored. Around one draw at a time; render thread.
class FrontFaceScope final {
public:
  FrontFaceScope(const RenderDevice *dev, bool mirrored) noexcept
      : m_device(mirrored ? dev : nullptr) {
    if (m_device != nullptr) {
      m_device->set_front_face(FrontFace::Clockwise);
    }
  }
  ~FrontFaceScope() noexcept {
    if (m_device != nullptr) {
      m_device->set_front_face(FrontFace::CounterClockwise);
    }
  }
  FrontFaceScope(const FrontFaceScope &) = delete;
  FrontFaceScope &operator=(const FrontFaceScope &) = delete;

private:
  const RenderDevice *m_device = nullptr;
};

} // namespace engine::renderer
