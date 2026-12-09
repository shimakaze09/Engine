// GPU regression for issue #1297: on the frame where the window changed size,
// the image was presented in a corner of the back buffer. The window took
// its new size at an event pump, but the device reset its swapchain only
// after the frame was submitted, so for that frame the back buffer kept its
// old size. The frame sized its views and its present viewport from the
// window, so it drew a new-size image into a new-size corner of the old
// back buffer. The device now resets when a frame begins. On
// macOS the runner's small screen shrinks every window when it is first
// shown, which made this look like wrong lighting on the process's third
// frame.
//
// A cube faces the camera dead centre, against a sky that is the same to
// its left and right. Every capture, from before a resize through the
// frames after it, must show the same picture: the cube's face at the frame
// centre reading as it did before, and the sky at 15 % and 85 % of the
// width matching each other. A misplaced image moves the face off the
// centre and puts the old back buffer's edge under one of the sky
// samples. The window shrinks once and then grows, and each resize must
// reach the back buffer within the frames read.
//
// One frame per resize may yield no capture, because no backend can read
// that frame back. bgfx skips a Vulkan frame on which it recreates the
// swapchain, and nothing is presented that frame. On Direct3D 12 a
// capture reads one frame behind, so the frame before the reset is read
// after ResizeBuffers has released it, and the device drops that capture
// rather than write a blank one (a blank frame of the new size is what
// this test caught there before). A capture that does arrive is always
// checked.
#include "../gpu_scene_fixture.h"

#include "engine/core/platform.h"

#include <cmath>
#include <cstdint>
#include <cstdio>

namespace {

using engine::runtime::Entity;
using engine::runtime::kInvalidEntity;
using engine::runtime::World;
using engine::tests::CapturedFrame;

/// Frames read after each resize request. X11 applies a resize when its
/// configure event arrives, a frame or two after the request; six covers
/// that with room to spare, and every frame read is checked.
constexpr int kFramesPerResize = 6;

/// Frames a capture may take to arrive before that frame counts as one
/// that could not be read back: bgfx returns one within two frames, three
/// where Direct3D 12 holds it a frame.
constexpr int kCaptureDeliveryFrames = 3;

/// Frames per resize that may yield no capture (see the file comment).
constexpr int kUnreadableFramesPerResize = 1;

/// Half the side of each sampled block, in pixels.
constexpr std::uint32_t kBlockRadius = 4U;

/// Largest difference, in 8-bit green levels, between two readings of the
/// same view ray. The camera and scene are fixed, and a block at the same
/// fraction of the frame looks along the same rays at any size. Its centre
/// lands up to half a pixel apart between sizes, which moves a smooth sky
/// or a flat face by well under a level. Two levels also cover rounding
/// in the tonemap and the 8-bit readback.
constexpr double kSameRayTolerance = 2.0;

/// Smallest gap between the face and the sky for the scene to be the one
/// this test describes. A misplaced image is caught only if the face and
/// the sky read differently.
constexpr double kFaceSkyContrast = 20.0;

/// The mean green level of the block centred at (fx, fy), as fractions of
/// the frame.
double green_at(const CapturedFrame &frame, double fx, double fy) noexcept {
  const auto cx = static_cast<std::uint32_t>(fx * frame.width);
  const auto cy = static_cast<std::uint32_t>(fy * frame.height);
  return engine::tests::mean_channel(frame, 1U, cx - kBlockRadius,
                                     cy - kBlockRadius, cx + kBlockRadius + 1U,
                                     cy + kBlockRadius + 1U);
}

/// One capture's three readings.
struct Picture final {
  std::uint32_t width = 0U;
  std::uint32_t height = 0U;
  double face = 0.0;
  double skyLeft = 0.0;
  double skyRight = 0.0;
};

/// Captures the next frame and reads it; `what` names the capture file.
bool capture(engine::EnginePipeline &pipeline, const char *what,
             Picture *out) noexcept {
  char path[96] = {};
  std::snprintf(path, sizeof(path), "window_resize_present_%s.tga", what);
  CapturedFrame frame{};
  if (!engine::tests::capture_presented_frame(pipeline, path, &frame,
                                              kCaptureDeliveryFrames) ||
      (frame.width < 64U) || (frame.height < 64U)) {
    return false;
  }
  out->width = frame.width;
  out->height = frame.height;
  out->face = green_at(frame, 0.5, 0.5);
  out->skyLeft = green_at(frame, 0.15, 0.5);
  out->skyRight = green_at(frame, 0.85, 0.5);
  return true;
}

/// True when `picture` shows the scene as `reference` did; prints why not.
bool same_picture(const Picture &reference, const Picture &picture,
                  const char *what) noexcept {
  const bool faceHolds =
      std::fabs(picture.face - reference.face) <= kSameRayTolerance;
  const bool skyHolds =
      std::fabs(picture.skyLeft - picture.skyRight) <= kSameRayTolerance;
  if (!faceHolds || !skyHolds) {
    std::fprintf(stderr,
                 "FAIL: %s (%ux%u): face %.1f against %.1f before the "
                 "resize, sky %.1f left and %.1f right\n",
                 what, picture.width, picture.height, picture.face,
                 reference.face, picture.skyLeft, picture.skyRight);
  }
  return faceHolds && skyHolds;
}

/// Builds the scene: a camera at the origin looking down -Z, a cube whose
/// front face is 2 m away, and a sun shining along the view so that face is
/// fully lit.
bool build_scene(World &world) noexcept {
  if (!engine::tests::look_from(world, engine::math::Vec3(0.0F, 0.0F, 0.0F),
                                engine::math::Vec3(0.0F, 0.0F, -1.0F))) {
    return false;
  }
  engine::runtime::Transform cubeAt{};
  cubeAt.position = engine::math::Vec3(0.0F, 0.0F, -2.5F);
  const Entity cube = engine::tests::add_builtin_mesh(
      world, "builtin://cube", cubeAt, engine::math::Vec3(0.8F, 0.8F, 0.8F));
  const Entity sun = world.create_scene_object();
  engine::runtime::LightComponent light{};
  light.direction = engine::math::Vec3(0.0F, 0.0F, -1.0F);
  light.intensity = 2.0F;
  return (cube != kInvalidEntity) && (sun != kInvalidEntity) &&
         world.add_light_component(sun, light);
}

/// Requests `width` x `height` and checks every frame after it; false when
/// a frame misplaced the picture or the back buffer never changed size.
bool resize_and_check(engine::EnginePipeline &pipeline,
                      const Picture &reference, int width, int height,
                      std::uint32_t *backBufferWidth) noexcept {
  engine::core::WindowGeometry geometry{};
  geometry.width = width;
  geometry.height = height;
  if (!engine::core::platform_apply_window_geometry(geometry)) {
    std::fprintf(stderr, "FAIL: the window refused %dx%d\n", width, height);
    return false;
  }
  bool allHeld = true;
  bool resized = false;
  int unreadable = 0;
  for (int frame = 0; frame < kFramesPerResize; ++frame) {
    char what[48] = {};
    std::snprintf(what, sizeof(what), "%dx%d_frame%d", width, height, frame);
    Picture picture{};
    if (!capture(pipeline, what, &picture)) {
      if (++unreadable > kUnreadableFramesPerResize) {
        std::fprintf(stderr, "FAIL: %s: no capture, %d frames unreadable\n",
                     what, unreadable);
        return false;
      }
      std::printf("%s: no capture (the resize's unreadable frame)\n", what);
      continue;
    }
    allHeld = same_picture(reference, picture, what) && allHeld;
    resized = resized || (picture.width != *backBufferWidth);
  }
  if (!resized) {
    std::fprintf(stderr,
                 "FAIL: the back buffer stayed %u wide after asking for "
                 "%dx%d\n",
                 *backBufferWidth, width, height);
    return false;
  }
  Picture last{};
  if (!capture(pipeline, "settled", &last)) {
    return false;
  }
  *backBufferWidth = last.width;
  return allHeld;
}

int run(engine::EnginePipeline &pipeline, World &world) noexcept {
  using engine::tests::checked;
  checked(engine::core::cvar_set_string("r_fog_mode", "off"), "r_fog_mode");
  checked(engine::core::cvar_set_bool("r_bloom", false), "r_bloom");
  checked(engine::core::cvar_set_bool("r_ssao", false), "r_ssao");
  checked(engine::core::cvar_set_bool("r_fxaa", false), "r_fxaa");
  if (!build_scene(world)) {
    return 10;
  }
  // Past the window's first reveal, which on a small screen resizes it.
  if (!engine::tests::settle_frames(pipeline, 8)) {
    return 11;
  }
  Picture reference{};
  if (!capture(pipeline, "before", &reference)) {
    std::printf("SKIPPED: no readback\n");
    return 0;
  }
  if ((std::fabs(reference.face - reference.skyLeft) < kFaceSkyContrast) ||
      !same_picture(reference, reference, "before")) {
    std::fprintf(stderr,
                 "FAIL: the scene is not as framed: face %.1f, sky %.1f "
                 "left and %.1f right\n",
                 reference.face, reference.skyLeft, reference.skyRight);
    return 12;
  }
  std::uint32_t backBufferWidth = reference.width;
  // Both sizes fit the smallest CI screen (macOS, 1024x768), so the window
  // manager grants them as asked; the second is larger than the first.
  if (!resize_and_check(pipeline, reference, 800, 500, &backBufferWidth)) {
    return 13;
  }
  if (!resize_and_check(pipeline, reference, 960, 600, &backBufferWidth)) {
    return 14;
  }
  return 0;
}

} // namespace

/// Runs the suite.
int main() {
  return engine::tests::run_gpu_scene_test("window_resize_present_gpu_test",
                                           &run);
}
