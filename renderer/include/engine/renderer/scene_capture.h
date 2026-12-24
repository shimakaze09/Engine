// Scene captures: cameras whose view the next flush renders into a
// texture a material can sample, and the pass bit each capture's draws
// carry.
#pragma once

#include <cstddef>
#include <cstdint>

#include "engine/renderer/camera.h"
#include "engine/renderer/command_buffer_builder.h"
#include "engine/renderer/render_view.h"
#include "engine/renderer/texture_loader.h"

namespace engine::renderer {

// Scene capture (render-to-texture) requests, which the Game view's flush
// renders.
inline constexpr std::size_t kMaxSceneCaptures = 8U;
inline constexpr std::uint32_t kMinSceneCaptureSize = 16U;
inline constexpr std::uint32_t kMaxSceneCaptureSize = 2048U;

static_assert(kPassCaptureMask ==
                  ((kPassCaptureBase << kMaxSceneCaptures) - kPassCaptureBase),
              "one capture bit per capture slot");
static_assert(kPassReflectionProbe == (kPassCaptureBase << kMaxSceneCaptures),
              "the probe bit sits above the capture bits");

/// One render-to-texture request: capture camera plus target resolution.
struct SceneCaptureRequest final {
  CameraState camera{};
  std::uint32_t width = 256U;
  std::uint32_t height = 256U;
};

/// Clamps and fills the request into a safe runtime range for scene capture.
SceneCaptureRequest
normalize_scene_capture_request(const SceneCaptureRequest &request) noexcept;
/// Stores up to kMaxSceneCaptures requests for the Game view's next flush;
/// excess requests are dropped with a log. Pass count 0 to disable captures.
void set_scene_capture_requests(const SceneCaptureRequest *requests,
                                std::size_t count) noexcept;
/// Number of capture requests currently stored.
std::size_t scene_capture_request_count() noexcept;
/// LDR color texture rendered for capture slot `index` (request order);
/// invalid until that slot has been rendered by a flush.
DeviceTextureHandle get_scene_capture_texture(std::size_t index) noexcept;
/// Stable texture-system handle for capture slot `index`, usable as a
/// material albedo texture. Invalid until the slot is first requested via
/// set_scene_capture_requests; resolves to "no texture" until the slot's
/// target is created by a flush.
TextureHandle scene_capture_texture_handle(std::size_t index) noexcept;

} // namespace engine::renderer
