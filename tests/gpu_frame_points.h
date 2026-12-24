// Where a point of the scene is in a captured frame and what lies behind a
// pixel, for the gpu-labelled suites that measure the image at places they
// name in the world.

#pragma once

#include <cmath>

#include "gpu_frame_capture.h"

#include "engine/math/mat4.h"
#include "engine/math/transform.h"
#include "engine/math/vec3.h"
#include "engine/math/vec4.h"
#include "engine/renderer/camera.h"
#include "engine/renderer/command_buffer.h"

namespace engine::tests {

/// The pixel of `frame`, drawn from `camera`, that shows the world point
/// `point`. False for a point behind the camera or within eight pixels of the
/// frame's edge, where a block around it would leave the frame.
inline bool pixel_of(const CapturedFrame &frame,
                     const renderer::CameraState &camera,
                     const math::Vec3 &point, int *outX, int *outY) noexcept {
  const float aspect =
      static_cast<float>(frame.width) / static_cast<float>(frame.height);
  const math::Mat4 viewProjection =
      math::mul(renderer::camera_projection_matrix(camera, aspect),
                math::look_at(camera.position, camera.target, camera.up));
  const math::Vec4 clip =
      math::mul(viewProjection, math::Vec4(point.x, point.y, point.z, 1.0F));
  if (!(clip.w > 0.0F)) {
    return false;
  }
  const float ndcX = clip.x / clip.w;
  const float ndcY = clip.y / clip.w;
  *outX =
      static_cast<int>((ndcX * 0.5F + 0.5F) * static_cast<float>(frame.width));
  *outY =
      static_cast<int>((0.5F - ndcY * 0.5F) * static_cast<float>(frame.height));
  return (*outX > 8) && (*outY > 8) &&
         (*outX < static_cast<int>(frame.width) - 8) &&
         (*outY < static_cast<int>(frame.height) - 8);
}

/// The same for a frame drawn from the active camera.
inline bool pixel_of(const CapturedFrame &frame, const math::Vec3 &point,
                     int *outX, int *outY) noexcept {
  return pixel_of(frame, renderer::get_active_camera(), point, outX, outY);
}

/// The unit direction in which the active camera sees the middle of the
/// pixel (x, y) of `frame`.
inline math::Vec3 pixel_ray(const CapturedFrame &frame, int x, int y) noexcept {
  const renderer::CameraState camera = renderer::get_active_camera();
  const math::Vec3 forward =
      math::normalize(math::sub(camera.target, camera.position));
  const math::Vec3 right = math::normalize(math::cross(forward, camera.up));
  const math::Vec3 up = math::cross(right, forward);
  const auto width = static_cast<float>(frame.width);
  const auto height = static_cast<float>(frame.height);
  const float reach = std::tan(camera.fovRadians * 0.5F);
  const float across =
      ((2.0F * (static_cast<float>(x) + 0.5F)) - width) * reach / height;
  const float along =
      (height - (2.0F * (static_cast<float>(y) + 0.5F))) * reach / height;
  return math::normalize(math::add(
      forward, math::add(math::mul(right, across), math::mul(up, along))));
}

} // namespace engine::tests
