// Verifies that the marks the Scene view draws about a selected object lie on
// the object in the frame they are drawn in (#1693). They were queued while the
// panels were drawn, after the view they are in, so every frame showed those of
// the frame before; and between two fixed steps they stood where the last step
// had left the object, not where the frame draws its mesh.
//
// The editor runs on SDL's dummy video driver (bgfx's Noop renderer, as
// engine_integration_project_loading_screen runs) over the production pipeline,
// on a project of the test's own. What waits to be drawn is read when the
// editor has begun its frame, right before the pipeline draws the views. For
// every kind of mark, an object that flies and turns during Play has the marks
// of one standing still where the frame draws it, and one moved in Edit mode
// has them there in the very next frame. A light is picked by its icon, with a
// click or a marquee, where the frame shows it. Without a Scene view nothing
// waits: the Game view would draw it. The frustum of a Camera on a spring arm
// is the one the Game view looks through, not one at the object (#1700).

#if defined(__clang__) && (defined(__x86_64__) || defined(__i386__)) &&        \
    !defined(__PRFCHWINTRIN_H)
#define __PRFCHWINTRIN_H // NOLINT(bugprone-reserved-identifier)
#endif

#include "imgui.h"

#include "../asset_root.h"
#include "../test_harness.h"
#include "../user_data_folder.h"
#include "editor_grid.h"
#include "editor_light_gizmos.h"
#include "editor_panel_windows.h"
#include "editor_play_mode.h"
#include "editor_scene_query.h"
#include "editor_session.h"

#include "engine/core/debug_draw.h"
#include "engine/core/engine_stats.h"
#include "engine/core/simulation_clock.h"
#include "engine/editor/camera_frustum_overlay.h"
#include "engine/editor/editor_camera.h"
#include "engine/engine.h"
#include "engine/math/frustum.h"
#include "engine/math/mat4.h"
#include "engine/math/transform.h"
#include "engine/math/vec3.h"
#include "engine/project.h"
#include "engine/renderer/camera.h"
#include "engine/runtime/editor_bridge.h"
#include "engine/runtime/engine_pipeline.h"
#include "engine/runtime/interpolated_transform.h"
#include "engine/runtime/scene_serializer.h"
#include "engine/runtime/world.h"

#include <array>
#include <cmath>
#include <cstddef>
#include <cstdint>
#include <cstdio>
#include <filesystem>
#include <string>
#include <system_error>

namespace {

namespace core = engine::core;
namespace ed = engine::editor;
namespace fs = std::filesystem;
namespace math = engine::math;
namespace rt = engine::runtime;

engine::tests::TestContext g_tests;

/// What waited to be drawn when one frame's views were, and how that frame
/// shows the selected object.
struct FrameMarks final {
  std::array<core::DebugLine, 128> lines{};
  std::array<core::DebugSphere, 4> spheres{};
  std::size_t lineCount = 0U;
  std::size_t sphereCount = 0U;
  float moment = 1.0F;
  math::Mat4 drawn{};
};

/// The editor's own bridge, and what the copy below saw through it.
const rt::EditorBridge *g_editor = nullptr;
FrameMarks g_frame;
bool g_sceneViewDrawn = false;
/// Marks still waiting when the editor's next frame began: the panels queued
/// them after the view they belong in was drawn.
std::size_t g_late = 0U;
/// Marks queued in a frame that draws no Scene view.
std::size_t g_stray = 0U;

std::size_t read_marks(FrameMarks *out) noexcept {
  out->lineCount =
      core::debug_draw_get_lines(out->lines.data(), out->lines.size());
  out->sphereCount =
      core::debug_draw_get_spheres(out->spheres.data(), out->spheres.size());
  return out->lineCount + out->sphereCount;
}

/// The matrix a mesh on `entity` is drawn with, `moment` of the way through
/// the last fixed step.
math::Mat4 drawn_matrix(rt::Entity entity, float moment) noexcept {
  const rt::World *world = ed::editor_session().world;
  const rt::WorldTransform *pose =
      (world != nullptr) ? world->get_world_transform_read_ptr(entity)
                         : nullptr;
  return (pose != nullptr)
             ? rt::interpolated_world_matrix(*world, entity, *pose, moment)
             : math::Mat4();
}

bool watched_scene_view(engine::renderer::RenderViewDesc *out) noexcept {
  g_sceneViewDrawn = g_editor->scene_view(out);
  return g_sceneViewDrawn;
}

void watched_new_frame(float moment) noexcept {
  FrameMarks frame{};
  g_late += read_marks(&frame);
  g_editor->new_frame(moment);
  const std::size_t waiting = read_marks(&frame);
  g_stray += g_sceneViewDrawn ? 0U : waiting;
  frame.moment = moment;
  frame.drawn = drawn_matrix(ed::selected_entity(), moment);
  g_frame = frame;
  // The views would draw and age them, and here nothing draws.
  core::debug_draw_tick();
}

/// Runs a frame of `steps` fixed steps' time, expecting `whole` of them to run.
bool run_frame(engine::EnginePipeline &pipeline, double steps,
               std::uint32_t whole) noexcept {
  return pipeline.set_frame_delta_override(steps * core::kFixedDeltaSeconds) &&
         pipeline.execute_frame() &&
         (core::get_engine_stats().fixedSteps == whole);
}

/// Runs frames that take no time, enough for a panel just asked for to be
/// drawn and for the pipeline to hear of it.
bool settle(engine::EnginePipeline &pipeline) noexcept {
  bool ran = true;
  for (int i = 0; i < 4; ++i) {
    ran = run_frame(pipeline, 0.0, 0U) && ran;
  }
  return ran;
}

/// Starts Play with the Scene view in front; Play brings up the Game view.
bool play(engine::EnginePipeline &pipeline) noexcept {
  ed::start_play_mode();
  ed::show_panel(ed::EditorPanel::Scene);
  return settle(pipeline) && g_sceneViewDrawn;
}

bool stop(engine::EnginePipeline &pipeline) noexcept {
  ed::stop_play_mode();
  return settle(pipeline) && g_sceneViewDrawn;
}

/// One kind of mark: the component it is drawn for, and how much it queues.
struct MarkKind final {
  const char *name;
  bool (*add)(rt::World &world, rt::Entity entity) noexcept;
  std::size_t lines;
  std::size_t spheres;
};

bool add_box(rt::World &world, rt::Entity entity) noexcept {
  return world.add_collider(entity, rt::Collider{});
}

bool add_sun(rt::World &world, rt::Entity entity) noexcept {
  return world.add_light_component(entity, rt::LightComponent{});
}

bool add_lamp(rt::World &world, rt::Entity entity) noexcept {
  return world.add_point_light_component(entity, rt::PointLightComponent{});
}

bool add_spot(rt::World &world, rt::Entity entity) noexcept {
  rt::SpotLightComponent spot{};
  spot.direction = math::Vec3(1.0F, -0.5F, 0.25F);
  spot.radius = 3.0F;
  return world.add_spot_light_component(entity, spot);
}

bool add_sound(rt::World &world, rt::Entity entity) noexcept {
  rt::AudioSourceComponent source{};
  source.playOnStart = false;
  return world.add_audio_source(entity, source);
}

bool add_camera(rt::World &world, rt::Entity entity) noexcept {
  rt::CameraComponent camera{};
  camera.farPlane = 3.0F;
  return world.add_camera_component(entity, camera);
}

bool add_camera_on_arm(rt::World &world, rt::Entity entity) noexcept {
  return add_camera(world, entity) &&
         world.add_spring_arm(entity, rt::SpringArmComponent{});
}

constexpr std::array<MarkKind, 7> kKinds = {{
    {"a collider's box", &add_box, 12U, 0U},
    {"a sun's arrow", &add_sun, ed::kArrowLineCount, 0U},
    {"a point light's range", &add_lamp, 0U, 1U},
    {"a spot light's cones", &add_spot, 2U * ed::kConeLineCount, 0U},
    {"a sound's reach", &add_sound, 0U, 2U},
    {"a camera's frustum", &add_camera, 12U, 0U},
    {"a spring arm's camera's frustum", &add_camera_on_arm, 12U, 0U},
}};

/// A body `velocity` carries, that turns too when `turning`.
rt::RigidBody flying_body(const math::Vec3 &velocity, bool turning) noexcept {
  rt::RigidBody body{};
  body.velocity = velocity;
  body.angularVelocity = turning ? math::Vec3(0.5F, 4.0F, 1.0F) : math::Vec3();
  body.inertiaAuthored = true;
  body.gravityScale = 0.0F;
  return body;
}

/// Leaves the World with one object, tilted and stretched and marked by
/// `kind`, selected; kInvalidEntity when it cannot.
rt::Entity put_object(rt::World &world, const MarkKind &kind) noexcept {
  rt::reset_world(world);
  rt::Transform at{};
  at.position = math::Vec3(-1.0F, 1.0F, 0.5F);
  at.rotation = math::normalize(math::Quat(0.2F, 0.3F, -0.1F, 0.9F));
  at.scale = math::Vec3(1.5F, 1.0F, 0.75F);
  const rt::Entity object = world.create_scene_object(at);
  if ((object == rt::kInvalidEntity) || !kind.add(world, object)) {
    return rt::kInvalidEntity;
  }
  ed::select_entity(object, false);
  return object;
}

/// A tenth of a millimetre: what rounding may leave of a place a few metres
/// off that was taken apart into a transform and put together again. A step
/// carries the objects here a thousand times as far.
constexpr float kRounding = 1.0e-4F;

bool same_place(const core::DebugVec3 &a, const core::DebugVec3 &b) noexcept {
  return (std::fabs(a.x - b.x) <= kRounding) &&
         (std::fabs(a.y - b.y) <= kRounding) &&
         (std::fabs(a.z - b.z) <= kRounding);
}

/// Whether both frames draw the same lines and spheres, in the same order.
bool same_marks(const FrameMarks &a, const FrameMarks &b) noexcept {
  bool same = (a.lineCount == b.lineCount) && (a.sphereCount == b.sphereCount);
  for (std::size_t i = 0U; same && (i < a.lineCount); ++i) {
    same = same_place(a.lines[i].from, b.lines[i].from) &&
           same_place(a.lines[i].to, b.lines[i].to);
  }
  for (std::size_t i = 0U; same && (i < a.sphereCount); ++i) {
    same = same_place(a.spheres[i].center, b.spheres[i].center) &&
           (std::fabs(a.spheres[i].radius - b.spheres[i].radius) <= kRounding);
  }
  return same;
}

void check_kind(const MarkKind &kind, bool ok, const char *what) noexcept {
  char text[192] = {};
  std::snprintf(text, sizeof(text), "%s: %s", kind.name, what);
  g_tests.check(ok, text);
}

math::Vec3 place_of(const math::Mat4 &pose) noexcept {
  return math::Vec3(pose.columns[3].x, pose.columns[3].y, pose.columns[3].z);
}

/// A frame of Play: its time in steps, and the whole steps that run in it once
/// the frames before it have left their part.
struct PlayFrame final {
  double steps;
  std::uint32_t whole;
};
constexpr std::array<PlayFrame, 3> kFrames = {
    {{1.5, 1U}, {0.25, 0U}, {2.5, 3U}}};

/// Flies the object `kind` marks through kFrames, keeping what each shows.
std::array<FrameMarks, kFrames.size()> fly(engine::EnginePipeline &pipeline,
                                           const MarkKind &kind) noexcept {
  std::array<FrameMarks, kFrames.size()> flight =
      std::array<FrameMarks, kFrames.size()>();
  rt::World &world = *ed::editor_session().world;
  const rt::Entity object = put_object(world, kind);
  const rt::RigidBody body = flying_body(math::Vec3(6.0F, 1.5F, -3.0F), true);
  check_kind(kind,
             (object != rt::kInvalidEntity) &&
                 world.add_rigid_body(object, body) && play(pipeline),
             "the object takes off before a Scene view");
  for (std::size_t i = 0U; i < kFrames.size(); ++i) {
    check_kind(kind, run_frame(pipeline, kFrames[i].steps, kFrames[i].whole),
               "a frame runs the steps its time holds");
    const float moment = core::get_engine_stats().interpolationAlpha;
    check_kind(kind, (moment > 0.0F) && (moment < 1.0F),
               "the frame falls between two steps");
    check_kind(kind, g_frame.moment == moment,
               "the editor is told the moment the frame shows");
    const math::Vec3 stepped =
        place_of(drawn_matrix(ed::selected_entity(), 1.0F));
    check_kind(kind,
               math::length(math::sub(place_of(g_frame.drawn), stepped)) >
                   (100.0F * kRounding),
               "the step has carried the object past where it is drawn");
    flight[i] = g_frame;
  }
  check_kind(kind, stop(pipeline), "Play stops");
  return flight;
}

/// EXPECTATION: an object has its marks where the frame draws it, flying or
/// just moved by hand.
void check_marks(engine::EnginePipeline &pipeline,
                 const MarkKind &kind) noexcept {
  const std::array<FrameMarks, kFrames.size()> flight = fly(pipeline, kind);
  rt::World &world = *ed::editor_session().world;
  const rt::Entity object = put_object(world, kind);
  check_kind(kind, run_frame(pipeline, 1.0, 0U), "the object stands");
  for (const FrameMarks &flown : flight) {
    rt::Transform there{};
    check_kind(kind,
               math::decompose_trs(flown.drawn, &there.position,
                                   &there.rotation, &there.scale) &&
                   world.add_transform(object, there) &&
                   run_frame(pipeline, 1.0, 0U),
               "the object is put where a frame of its flight showed it");
    const FrameMarks moved = g_frame;
    check_kind(kind,
               (moved.lineCount == kind.lines) &&
                   (moved.sphereCount == kind.spheres),
               "it has its own marks and no others");
    check_kind(kind, same_marks(flown, moved),
               "its marks were on it in flight, between two steps");
    check_kind(kind, run_frame(pipeline, 1.0, 0U) && same_marks(moved, g_frame),
               "its marks are on it in the first frame after it is moved");
  }
}

/// EXPECTATION: a camera's frustum is as much wider than high as the Scene
/// view's image.
void check_frustum_shape(engine::EnginePipeline &pipeline) noexcept {
  rt::World &world = *ed::editor_session().world;
  const rt::Entity camera = put_object(world, kKinds[5]);
  g_tests.check(world.add_transform(camera, rt::Transform{}) &&
                    run_frame(pipeline, 1.0, 0U),
                "a camera stands in the middle, not turned");
  float width = 0.0F;
  float height = 0.0F;
  for (std::size_t i = 0U; i < g_frame.lineCount; ++i) {
    width = std::fmax(width, std::fabs(g_frame.lines[i].to.x));
    height = std::fmax(height, std::fabs(g_frame.lines[i].to.y));
  }
  const ed::EditorSession &session = ed::editor_session();
  const float image = static_cast<float>(session.sceneViewPixelWidth) /
                      static_cast<float>(session.sceneViewPixelHeight);
  g_tests.check(std::fabs((width / height) - image) <= kRounding,
                "its frustum has the shape of the view");
}

/// EXPECTATION: the frustum of a Camera on a spring arm is the view the Game
/// view has from the arm's end.
void check_arm_frustum(engine::EnginePipeline &pipeline) noexcept {
  const rt::Entity rig = put_object(*ed::editor_session().world, kKinds[6]);
  g_tests.check((rig != rt::kInvalidEntity) && run_frame(pipeline, 1.0, 0U),
                "a camera on a spring arm stands");
  const ed::EditorSession &session = ed::editor_session();
  const engine::renderer::CameraState game =
      engine::renderer::get_active_camera();
  const math::Vec3 object = place_of(drawn_matrix(rig, 1.0F));
  g_tests.check(math::length(math::sub(game.position, object)) > 4.0F,
                "the Game view looks from well behind the object");
  ed::draw_camera_frustum_wireframe(
      game, static_cast<float>(session.sceneViewPixelWidth) /
                static_cast<float>(session.sceneViewPixelHeight));
  FrameMarks looked{};
  static_cast<void>(read_marks(&looked));
  core::debug_draw_tick();
  g_tests.check((looked.lineCount == kKinds[6].lines) &&
                    same_marks(looked, g_frame),
                "its frustum is the one the Game view looks through");
}

/// EXPECTATION: the Scene view has its grid and the selection's marks; behind
/// the Game view neither is queued, playing or not.
void check_hidden_scene_view(engine::EnginePipeline &pipeline) noexcept {
  const MarkKind &kind = kKinds[0];
  ed::editor_session().showGrid = true;
  g_tests.check(
      (put_object(*ed::editor_session().world, kind) != rt::kInvalidEntity) &&
          run_frame(pipeline, 1.0, 0U) &&
          (g_frame.lineCount == (ed::kGridLineCount + kind.lines)),
      "the Scene view draws its grid and the selection's marks");
  ed::show_panel(ed::EditorPanel::Game);
  g_tests.check(settle(pipeline) && !g_sceneViewDrawn &&
                    (g_frame.lineCount == 0U),
                "behind the Game view neither is queued");
  ed::show_panel(ed::EditorPanel::Scene);
  g_tests.check(settle(pipeline) && g_sceneViewDrawn &&
                    (g_frame.lineCount == (ed::kGridLineCount + kind.lines)),
                "both are back with the Scene view");
  ed::start_play_mode();
  g_tests.check(settle(pipeline) && !g_sceneViewDrawn &&
                    (g_frame.lineCount == 0U),
                "neither is queued in Play, which shows the Game view");
  g_tests.check(stop(pipeline), "that Play stops");
  ed::editor_session().showGrid = false;
}

/// Where the Scene view shows the world point `place`, in window pixels.
ImVec2 on_screen(const math::Vec3 &place) noexcept {
  const ed::EditorSession &session = ed::editor_session();
  const ImVec2 size = session.sceneViewportScreenSize;
  const engine::renderer::CameraState camera =
      ed::editor_camera_state(session.editorCamera);
  const math::Mat4 view = math::mul(
      engine::renderer::camera_projection_matrix(camera, size.x / size.y),
      math::look_at(camera.position, camera.target, camera.up));
  math::Vec3 ndc{};
  g_tests.check(math::project_to_ndc(view, place, &ndc),
                "the place is before the camera");
  return ImVec2(
      session.sceneViewportScreenPos.x + ((ndc.x + 1.0F) * 0.5F * size.x),
      session.sceneViewportScreenPos.y + ((1.0F - ndc.y) * 0.5F * size.y));
}

/// Presses the left button `reach` pixels up and left of `middle` and lets it
/// go as far down and right of it, over frames that take no time.
bool drag_over(engine::EnginePipeline &pipeline, const ImVec2 &middle,
               float reach) noexcept {
  ImGuiIO &io = ImGui::GetIO();
  io.AddMousePosEvent(middle.x - reach, middle.y - reach);
  bool ran = run_frame(pipeline, 0.0, 0U);
  io.AddMouseButtonEvent(ImGuiMouseButton_Left, true);
  ran = run_frame(pipeline, 0.0, 0U) && ran;
  io.AddMousePosEvent(middle.x + reach, middle.y + reach);
  ran = run_frame(pipeline, 0.0, 0U) && ran;
  io.AddMouseButtonEvent(ImGuiMouseButton_Left, false);
  return run_frame(pipeline, 0.0, 0U) && ran;
}

/// EXPECTATION: a click on a fast light's icon, where the frame shows it, and a
/// marquee round that place select the light, though its last step ended well
/// beyond.
void check_icon_picks(engine::EnginePipeline &pipeline) noexcept {
  rt::World &world = *ed::editor_session().world;
  rt::Entity light = put_object(world, kKinds[2]);
  g_tests.check(
      (light != rt::kInvalidEntity) &&
          world.add_rigid_body(
              light, flying_body(math::Vec3(240.0F, 0.0F, 0.0F), false)) &&
          play(pipeline) && run_frame(pipeline, 1.5, 1U),
      "a light flies fast");
  // Play has built the World anew.
  light = ed::selected_entity();
  ed::clear_entity_selection();
  const ImVec2 shown = on_screen(place_of(drawn_matrix(light, g_frame.moment)));
  const ImVec2 stepped = on_screen(place_of(drawn_matrix(light, 1.0F)));
  const ed::SceneIconMetrics icon = ed::scene_icon_metrics(
      ed::editor_session().uiScale, ed::editor_session().iconScale);
  g_tests.check(std::hypot(shown.x - stepped.x, shown.y - stepped.y) >
                    (2.0F * icon.radius),
                "its icon is clear of where the step left the light");
  g_tests.check(drag_over(pipeline, shown, 0.0F) &&
                    (light != rt::kInvalidEntity) &&
                    (ed::selected_entity() == light),
                "a click on the icon where it shows picks the light");
  ed::clear_entity_selection();
  g_tests.check(drag_over(pipeline, shown, icon.radius) &&
                    (ed::selected_entity() == light),
                "a marquee over the icon where it shows takes the light");
  g_tests.check(stop(pipeline), "the light's Play stops");
}

void run_checks(engine::EnginePipeline &pipeline) noexcept {
  // The splash covers the first frames, and the startup scene opens in them.
  g_tests.check(settle(pipeline) && settle(pipeline),
                "the editor's first frames run");
  ed::EditorSession &session = ed::editor_session();
  session.editorCamera = ed::EditorCamera{};
  session.showGrid = false;
  ed::show_panel(ed::EditorPanel::Scene);
  g_tests.check((session.world != nullptr) && settle(pipeline) &&
                    g_sceneViewDrawn,
                "the Scene view is shown");
  if (g_tests.failed() != 0) {
    return;
  }
  for (const MarkKind &kind : kKinds) {
    check_marks(pipeline, kind);
  }
  check_hidden_scene_view(pipeline);
  check_frustum_shape(pipeline);
  check_arm_frustum(pipeline);
  check_icon_picks(pipeline);
  g_tests.check(g_late == 0U, "no panel queues a mark after the view is drawn");
  g_tests.check(g_stray == 0U, "no mark is queued without a Scene view");
}

/// Runs the checks in the editor, on a new project in `folder`.
void run_editor(const fs::path &folder) {
  const std::string location = folder.string();
  const std::string engineRoot = engine::tests::engine_root_path();
  const std::string templateDirectory =
      (fs::path(engineRoot) / "templates~/empty_project").string();
  char projectFile[engine::kProjectOsPathCapacity] = {};
  engine::ProjectStorage storage{};
  engine::EngineConfig config{};
  config.audioNullDevice = true;
  if (!engine::create_project(location.c_str(), "Marks",
                              templateDirectory.c_str(), projectFile,
                              sizeof(projectFile))
           .has_value() ||
      !engine::open_project(projectFile, &storage, &config).has_value()) {
    g_tests.fail("a new project opens");
    return;
  }
  config.engineRoot = engineRoot.c_str();
  // A window the dummy driver's 1024 x 768 display holds whole.
  config.core.platform.width = 1000;
  config.core.platform.height = 700;
  if (!engine::bootstrap(config)) {
    g_tests.fail("the editor starts");
    return;
  }
  engine::EnginePipeline pipeline;
  if (pipeline.initialize(0U)) {
    run_checks(pipeline);
  } else {
    g_tests.fail("the pipeline starts");
  }
  pipeline.teardown();
  engine::shutdown();
}

} // namespace

int main() {
  std::error_code error{};
  const fs::path scratch = fs::absolute("editor_scene_marks_scratch", error);
  fs::remove_all(scratch, error);
  engine::tests::UserDataFolder user;
  g_editor = rt::editor_bridge();
  g_tests.check((g_editor != nullptr) && user.use(scratch / "user"),
                "the editor runs with a folder of the test's own");
  if (g_tests.failed() == 0) {
    rt::EditorBridge watched = *g_editor;
    watched.scene_view = &watched_scene_view;
    watched.new_frame = &watched_new_frame;
    rt::set_editor_bridge(&watched);
    run_editor(scratch);
    rt::set_editor_bridge(g_editor);
  }
  fs::remove_all(scratch, error);
  return g_tests.finish("editor_scene_marks");
}
