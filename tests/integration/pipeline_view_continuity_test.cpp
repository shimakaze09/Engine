// Which images of the Game view follow on from its last one, through the
// production EnginePipeline headless (#1705). Motion blur takes the way
// between two images for a movement and smears along it, so before, the
// first image after a cut, of a scene just loaded and of a view shown again
// was smeared from where another view had things. Such an image follows
// nothing now, nor does one whose camera changed the kind of its projection,
// and none does while an editor stands still; the image after it follows
// again, as does each one of a camera that moves and of a hand-over that
// takes time. engine_integration_motion_blur_gpu shows that what follows
// nothing stays sharp. Every frame's delta is injected, so nothing depends
// on timing. A build without cooked shaders draws no view, and skips.

#include "../asset_root.h"
#include "../cvar_int.h"
#include "../test_harness.h"
#include "command_buffer_test_hooks.h"
#include "engine/core/engine_stats.h"
#include "engine/core/simulation_clock.h"
#include "engine/engine.h"
#include "engine/renderer/camera.h"
#include "engine/renderer/command_buffer.h"
#include "engine/renderer/render_view.h"
#include "engine/runtime/editor_bridge.h"
#include "engine/runtime/engine_pipeline.h"
#include "engine/runtime/physics_bridge.h"
#include "engine/runtime/scene_serializer.h"
#include "engine/runtime/world.h"

#include <cstdint>
#include <cstdio>

namespace {

namespace rt = engine::runtime;

using engine::EnginePipeline;
using engine::math::Vec3;
using engine::renderer::CameraState;
using engine::renderer::RenderViewId;

engine::tests::TestContext g_tests;

rt::World *g_world = nullptr;
bool g_playing = true;
/// The Game panel, and the Scene panel, as an editor shows or hides them.
bool g_visible = true;
bool g_sceneShown = false;

void capture_world(rt::World *world) noexcept { g_world = world; }
bool is_playing() noexcept { return g_playing; }
bool never_paused() noexcept { return false; }
bool game_view_visible() noexcept { return g_visible; }
bool scene_view(engine::renderer::RenderViewDesc *out) noexcept {
  out->width = 320;
  out->height = 180;
  return g_sceneShown;
}

/// What one frame drew of the Game view.
struct Image final {
  /// Whether the frame drew one at all.
  bool drawn = false;
  /// Whether it follows on from the view's last one.
  bool follows = false;
  CameraState camera{};
};

/// Runs one frame `steps` fixed steps long.
Image next_image(EnginePipeline &pipeline, double steps) noexcept {
  const std::uint64_t before =
      engine::renderer::render_view_frame_count(RenderViewId::Game);
  Image image{};
  if (!pipeline.set_frame_delta_override(steps *
                                         engine::core::kFixedDeltaSeconds) ||
      !pipeline.execute_frame()) {
    g_tests.fail("a frame runs");
    return image;
  }
  image.drawn = engine::renderer::render_view_frame_count(RenderViewId::Game) ==
                before + 1U;
  image.follows =
      engine::renderer::render_view_follows_last_image(RenderViewId::Game);
  image.camera = engine::renderer::render_view_camera(RenderViewId::Game);
  return image;
}

/// Whether each of the next `count` frames, a step long, draws an image that
/// follows on from the one before.
bool all_follow(EnginePipeline &pipeline, int count) noexcept {
  bool all = true;
  for (int i = 0; i < count; ++i) {
    const Image image = next_image(pipeline, 1.0);
    all = all && image.drawn && image.follows;
  }
  return all;
}

/// The two cameras' heights, which tell which of them an image shows.
constexpr float kFirstHeight = 1.0F;
constexpr float kSecondHeight = 3.0F;

struct Cameras final {
  rt::Entity first = rt::kInvalidEntity;
  rt::Entity second = rt::kInvalidEntity;
};

/// Rides a body across the scene, so no two steps see it from one place.
rt::Entity add_camera(float height, float priority, float blendSpeed) noexcept {
  rt::Transform transform{};
  transform.position = Vec3(-4.0F * height, height, 5.0F);
  const rt::Entity entity = g_world->create_scene_object(transform);
  rt::CameraComponent camera{};
  camera.priority = priority;
  camera.blendSpeed = blendSpeed;
  rt::RigidBody body{};
  body.velocity = Vec3(6.0F, 0.0F, 0.0F);
  return ((entity != rt::kInvalidEntity) &&
          g_world->add_camera_component(entity, camera) &&
          g_world->add_rigid_body(entity, body))
             ? entity
             : rt::kInvalidEntity;
}

/// Replaces the scene by one with two cameras, the first preferred.
Cameras load_two_cameras(float blendSpeed) noexcept {
  rt::reset_world(*g_world);
  rt::set_gravity(*g_world, 0.0F, 0.0F, 0.0F);
  const Cameras cameras{add_camera(kFirstHeight, 1.0F, blendSpeed),
                        add_camera(kSecondHeight, 0.0F, blendSpeed)};
  g_tests.check((cameras.first != rt::kInvalidEntity) &&
                    (cameras.second != rt::kInvalidEntity),
                "a scene with two cameras");
  return cameras;
}

/// Whether the renderer can draw a view here; skips the suite when it says
/// that it cannot, as in a build without cooked shaders.
bool can_draw(EnginePipeline &pipeline) noexcept {
  static_cast<void>(load_two_cameras(0.0F));
  static_cast<void>(next_image(pipeline, 1.0));
  const char *failure = engine::renderer::scene_rendering_failure();
  if (failure != nullptr) {
    g_tests.skip(failure);
  }
  return failure == nullptr;
}

/// Loads two cameras and draws until the first one's images follow.
Cameras show_first(EnginePipeline &pipeline, float blendSpeed) noexcept {
  const Cameras cameras = load_two_cameras(blendSpeed);
  static_cast<void>(next_image(pipeline, 1.0));
  g_tests.check(all_follow(pipeline, 3), "the first camera's images follow");
  return cameras;
}

/// Writes a Camera as the Inspector does: read whole, changed, written whole.
template <typename Change>
void edit_camera(rt::Entity entity, Change change) noexcept {
  rt::CameraComponent camera{};
  const bool read = g_world->get_camera_component(entity, &camera);
  change(camera);
  g_tests.check(read && g_world->add_camera_component(entity, camera),
                "a camera is edited");
}

void prefer(rt::Entity entity) noexcept {
  edit_camera(entity, [](rt::CameraComponent &camera) noexcept {
    camera.priority = 2;
  });
}

/// EXPECTATION: a scene's first image follows nothing of the scene before,
/// whose camera stood elsewhere; the rest follow, though the camera moves.
void check_loaded_scene(EnginePipeline &pipeline) noexcept {
  static_cast<void>(show_first(pipeline, 0.0F));
  static_cast<void>(load_two_cameras(0.0F));
  const Image first = next_image(pipeline, 1.0);
  g_tests.check(first.drawn && !first.follows,
                "a loaded scene's first image follows nothing");
  g_tests.check(all_follow(pipeline, 8), "each later one follows");
}

/// EXPECTATION: of a cut's frames, four to a step, only the first that shows
/// the second camera follows nothing.
void check_cut(EnginePipeline &pipeline) noexcept {
  const Cameras cameras = show_first(pipeline, 0.0F);
  prefer(cameras.second);
  bool cut = false;
  bool right = true;
  for (int i = 0; i < 12; ++i) {
    const Image image = next_image(pipeline, 0.25);
    const bool second = image.camera.position.y == kSecondHeight;
    right = right && image.drawn && (image.follows == (cut || !second));
    cut = cut || second;
  }
  g_tests.check(cut, "the second camera is cut to");
  g_tests.check(right, "only its first image follows nothing");
}

/// EXPECTATION: a frame of two steps, the first of which cut, still follows
/// nothing.
void check_cut_in_an_earlier_step(EnginePipeline &pipeline) noexcept {
  const Cameras cameras = show_first(pipeline, 0.0F);
  prefer(cameras.second);
  const Image image = next_image(pipeline, 2.0);
  g_tests.check(engine::core::get_engine_stats().fixedSteps == 2U,
                "a frame of two steps");
  g_tests.check(image.drawn && !image.follows &&
                    (image.camera.position.y == kSecondHeight),
                "a cut in its first step is not forgotten in its second");
  g_tests.check(all_follow(pipeline, 3), "and is over with that image");
}

/// EXPECTATION: a hand-over that takes time, half a second here, is one
/// movement from its first image to the last.
void check_hand_over(EnginePipeline &pipeline) noexcept {
  const Cameras cameras = show_first(pipeline, 2.0F);
  prefer(cameras.second);
  g_tests.check(all_follow(pipeline, 40), "a hand-over is one movement");
  g_tests.check(next_image(pipeline, 1.0).camera.position.y == kSecondHeight,
                "and arrives at the second camera");
}

/// EXPECTATION: a Game view shown again starts afresh, whether the Scene
/// view was drawn in the meantime or no view was.
void check_hidden(EnginePipeline &pipeline, bool sceneShown) noexcept {
  static_cast<void>(show_first(pipeline, 0.0F));
  g_visible = false;
  g_sceneShown = sceneShown;
  bool drawn = false;
  for (int i = 0; i < 3; ++i) {
    drawn = drawn || next_image(pipeline, 1.0).drawn;
  }
  g_visible = true;
  g_sceneShown = false;
  g_tests.check(!drawn, "a hidden view draws nothing");
  const Image shown = next_image(pipeline, 1.0);
  g_tests.check(shown.drawn && !shown.follows,
                "shown again, its first image follows nothing");
  g_tests.check(all_follow(pipeline, 3), "the next ones follow");
}

/// EXPECTATION: so does one that had no camera to draw through.
void check_without_camera(EnginePipeline &pipeline) noexcept {
  const Cameras cameras = show_first(pipeline, 0.0F);
  const auto switch_cameras = [&cameras](bool on) noexcept {
    for (const rt::Entity entity : {cameras.first, cameras.second}) {
      edit_camera(entity, [on](rt::CameraComponent &camera) noexcept {
        camera.active = on;
      });
    }
  };
  switch_cameras(false);
  g_tests.check(!next_image(pipeline, 1.0).drawn,
                "a view without a camera draws nothing");
  switch_cameras(true);
  const Image again = next_image(pipeline, 1.0);
  g_tests.check(again.drawn && !again.follows,
                "with one again, its first image follows nothing");
  g_tests.check(all_follow(pipeline, 3), "and the next ones follow");
}

/// EXPECTATION: between two kinds of projection nothing on screen moved, it
/// is drawn by another rule: one image follows nothing, each way.
void check_projection(EnginePipeline &pipeline) noexcept {
  const Cameras cameras = show_first(pipeline, 0.0F);
  for (const std::uint32_t kind : {CameraState::kProjectionOrthographic,
                                   CameraState::kProjectionPerspective}) {
    edit_camera(cameras.first, [kind](rt::CameraComponent &camera) noexcept {
      camera.projection = kind;
    });
    int apart = 0;
    Image last{};
    for (int i = 0; i < 4; ++i) {
      last = next_image(pipeline, 1.0);
      apart += last.follows ? 0 : 1;
    }
    g_tests.check(last.camera.projection == kind, "the projection changes");
    g_tests.check((apart == 1) && last.follows,
                  "one image of the new projection follows nothing");
  }
}

/// EXPECTATION: while the editor is stopped no time passes, so no image
/// follows another, not even as the camera is moved; in play they do.
void check_stopped_editor(EnginePipeline &pipeline) noexcept {
  g_playing = false;
  const Cameras cameras = load_two_cameras(0.0F);
  bool drawn = true;
  bool follows = false;
  for (int i = 0; i < 4; ++i) {
    rt::Transform transform{};
    transform.position = Vec3(static_cast<float>(i), kFirstHeight, 5.0F);
    g_tests.check(g_world->add_transform(cameras.first, transform),
                  "the camera is moved");
    const Image image = next_image(pipeline, 1.0);
    drawn = drawn && image.drawn;
    follows = follows || image.follows;
  }
  g_tests.check(drawn && !follows, "a stopped editor's images follow nothing");
  g_playing = true;
  static_cast<void>(next_image(pipeline, 1.0));
  g_tests.check(all_follow(pipeline, 3), "in play they follow");
}

/// Runs the checks on one pipeline; what a failed start says.
const char *run() {
  EnginePipeline pipeline;
  const char *problem = nullptr;
  if (!pipeline.initialize(0U) || (g_world == nullptr)) {
    problem = "the pipeline starts";
  } else if (can_draw(pipeline)) {
    static_cast<void>(engine::tests::set_cvar_int("r_max_fps", 0));
    check_loaded_scene(pipeline);
    check_cut(pipeline);
    check_cut_in_an_earlier_step(pipeline);
    check_hand_over(pipeline);
    check_hidden(pipeline, false);
    check_hidden(pipeline, true);
    check_without_camera(pipeline);
    check_projection(pipeline);
    check_stopped_editor(pipeline);
    pipeline.clear_frame_delta_override();
  }
  pipeline.teardown();
  return problem;
}

} // namespace

int main() {
  if (!engine::tests::enter_asset_root()) {
    std::fprintf(stderr, "FAIL: the sample project is not beside the test\n");
    return 1;
  }
  rt::EditorBridge bridge{};
  bridge.set_world = &capture_world;
  bridge.is_playing = &is_playing;
  bridge.is_paused = &never_paused;
  bridge.scene_view = &scene_view;
  bridge.game_view_visible = &game_view_visible;
  rt::set_editor_bridge(&bridge);

  engine::EngineConfig config{};
  config.core.platform.headless = true;
  if (!engine::bootstrap(config)) {
    rt::set_editor_bridge(nullptr);
    std::fprintf(stderr, "FAIL: the engine starts\n");
    return 2;
  }
  const char *problem = run();
  if (problem != nullptr) {
    g_tests.fail(problem);
  }
  engine::shutdown();
  rt::set_editor_bridge(nullptr);
  return g_tests.finish("pipeline_view_continuity");
}
