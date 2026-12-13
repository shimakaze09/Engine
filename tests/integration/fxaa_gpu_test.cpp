// Verifies on a real render device that FXAA runs whenever it is on and
// temporal AA did not resolve the frame (#1455). FXAA draws the view's
// tonemapped image back into its scene colour, so the view's image
// (get_render_view_texture) is the scene colour after a frame it ran and
// the final target otherwise. With temporal AA off, FXAA is the view's
// only anti-aliasing and must run, as it must with temporal AA unavailable;
// with temporal AA on, the frame is already resolved and FXAA stays off.
// Until #1455 the scene resolve handed the post passes the scene colour on
// every frame temporal AA skipped, which FXAA read as a resolved frame, so
// it never ran.

#include "../gpu_scene_fixture.h"

#include "engine/renderer/command_buffer.h"
#include "engine/renderer/pass_resources.h"

#include <cstdio>

namespace {

using engine::renderer::DeviceTextureHandle;
using engine::runtime::Entity;
using engine::runtime::kInvalidEntity;
using engine::runtime::World;

/// Whether the Game view's image is its scene colour, which holds it only
/// once FXAA drew it there.
bool image_is_scene_colour() noexcept {
  const DeviceTextureHandle image = engine::renderer::get_render_view_texture(
      engine::renderer::RenderViewId::Game);
  return (image != engine::renderer::kInvalidDeviceTexture) &&
         (image == engine::renderer::pass_resource_texture(
                       engine::renderer::get_pass_resources(0U).sceneColor));
}

/// Draws a few frames with temporal AA `taa` and FXAA `fxaa`, and reports
/// whether FXAA ran on the last of them.
bool fxaa_ran(engine::EnginePipeline &pipeline, bool taa, bool fxaa,
              bool *outRan) noexcept {
  engine::tests::checked(engine::core::cvar_set_bool("r_taa", taa), "r_taa");
  engine::tests::checked(engine::core::cvar_set_bool("r_fxaa", fxaa), "r_fxaa");
  if (!engine::tests::settle_frames(pipeline, 3)) {
    return false;
  }
  *outRan = image_is_scene_colour();
  std::printf("r_taa %d, r_fxaa %d: FXAA %s\n", taa ? 1 : 0, fxaa ? 1 : 0,
              *outRan ? "ran" : "did not run");
  return true;
}

int run(engine::EnginePipeline &pipeline, World &world) noexcept {
  const Entity cube = engine::tests::add_builtin_mesh(
      world, "builtin://cube", engine::runtime::Transform{},
      engine::math::Vec3(0.8F, 0.8F, 0.8F));
  if ((cube == kInvalidEntity) ||
      !engine::tests::look_from(world, engine::math::Vec3(2.0F, 2.0F, 4.0F),
                                engine::math::Vec3(0.0F, 0.0F, 0.0F))) {
    return 10;
  }
  bool ran = false;
  if (!fxaa_ran(pipeline, false, true, &ran)) {
    return 11;
  }
  if (!ran) {
    std::fprintf(stderr, "FAIL: with temporal AA off, FXAA did not run\n");
    return 12;
  }
  if (!fxaa_ran(pipeline, false, false, &ran) || ran) {
    std::fprintf(stderr, "FAIL: FXAA ran with r_fxaa off\n");
    return 13;
  }
  if (!fxaa_ran(pipeline, true, true, &ran)) {
    return 14;
  }
  if (ran) {
    std::fprintf(stderr, "FAIL: FXAA ran over a frame temporal AA resolved\n");
    return 15;
  }
  return 0;
}

} // namespace

int main() { return engine::tests::run_gpu_scene_test("fxaa_gpu_test", &run); }
