// Verifies the Scene view's orientation gizmo (editor_orientation_gizmo.h)
// and its overlays. From the default camera, +X points right, +Y up and +Z
// at the viewer; the ends come farthest first; each axis view puts the
// eye on that side of the target; clicking an end on a headless ImGui
// frame turns the camera to it; clicking the gizmo's centre or the
// projection chip under it switches the projection; the 2D toggle starts
// a 2D view, in which the gizmo and chip are gone, and ends it again; and
// the overlays claim the presses on them, so the view's picking never
// sees those presses.

#if defined(__clang__) && (defined(__x86_64__) || defined(__i386__)) &&        \
    !defined(__PRFCHWINTRIN_H)
#define __PRFCHWINTRIN_H // NOLINT(bugprone-reserved-identifier)
#endif

#include "imgui.h"
#include "imgui_internal.h"

#include <array>
#include <cmath>

#include "../test_harness.h"
#include "editor_orientation_gizmo.h"
#include "editor_scene_overlays.h"
#include "editor_session.h"
#include "editor_theme.h"
#include "engine/core/cvar.h"
#include "engine/core/logging.h"
#include "engine/renderer/camera.h"

namespace {

using namespace engine::editor;

engine::tests::TestContext g_tests;

/// Float comparisons here are of sines and cosines of exact angles, good
/// to a few ulps; 1e-5 is far tighter than any wrong axis could pass.
constexpr float kTolerance = 1.0e-5F;

bool near(float a, float b) noexcept { return std::fabs(a - b) <= kTolerance; }

const OrientationArm &arm_of(const std::array<OrientationArm, 6> &arms,
                             std::uint8_t axis, bool positive) noexcept {
  for (const OrientationArm &arm : arms) {
    if ((arm.axis == axis) && (arm.positive == positive)) {
      return arm;
    }
  }
  return arms[0];
}

void check_arms() noexcept {
  EditorCamera camera{};
  camera.yaw = 0.0F;
  camera.pitch = 0.0F;
  const std::array<OrientationArm, 6> arms = orientation_arms(camera);
  const OrientationArm &x = arm_of(arms, 0U, true);
  const OrientationArm &y = arm_of(arms, 1U, true);
  const OrientationArm &z = arm_of(arms, 2U, true);
  g_tests.check(near(x.x, 1.0F) && near(x.y, 0.0F) && near(x.depth, 0.0F),
                "+X points right");
  g_tests.check(near(y.x, 0.0F) && near(y.y, -1.0F), "+Y points up");
  g_tests.check(near(z.depth, -1.0F), "+Z points at the viewer");
  bool ordered = true;
  for (std::size_t i = 1U; i < arms.size(); ++i) {
    ordered = ordered && (arms[i - 1U].depth >= arms[i].depth);
  }
  g_tests.check(ordered && (arms.back().axis == 2U) && arms.back().positive,
                "the ends come farthest first, the nearest last");
}

/// Where the eye sits from the target, as a unit vector.
void eye_direction(const EditorCamera &camera, float out[3]) noexcept {
  const engine::renderer::CameraState state = editor_camera_state(camera);
  const float dx = state.position.x - state.target.x;
  const float dy = state.position.y - state.target.y;
  const float dz = state.position.z - state.target.z;
  const float length = std::sqrt((dx * dx) + (dy * dy) + (dz * dz));
  out[0] = dx / length;
  out[1] = dy / length;
  out[2] = dz / length;
}

void check_axis_views() noexcept {
  EditorCamera camera{};
  const float expected[6][3] = {{1.0F, 0.0F, 0.0F}, {-1.0F, 0.0F, 0.0F},
                                {0.0F, 1.0F, 0.0F}, {0.0F, -1.0F, 0.0F},
                                {0.0F, 0.0F, 1.0F}, {0.0F, 0.0F, -1.0F}};
  bool all = true;
  bool facing = true;
  for (int i = 0; i < 6; ++i) {
    const auto axis = static_cast<std::uint8_t>(i / 2);
    const bool positive = (i % 2) == 0;
    look_from_axis(camera, axis, positive);
    float eye[3] = {};
    eye_direction(camera, eye);
    if (axis == 1U) {
      // The pitch limit keeps a top or bottom view a few degrees short.
      all = all && ((eye[1] * expected[i][1]) > 0.99F);
    } else {
      all = all && near(eye[0], expected[i][0]) && near(eye[1], 0.0F) &&
            near(eye[2], expected[i][2]);
    }
    // The end the camera now looks along points at the viewer.
    const std::array<OrientationArm, 6> arms = orientation_arms(camera);
    const OrientationArm end = arm_of(arms, axis, positive);
    facing = facing && (end.depth < -0.99F);
  }
  g_tests.check(all, "each axis view puts the eye on that side");
  g_tests.check(facing, "the chosen end then points at the viewer");
}

/// One frame of the overlays over a 640 by 400 image at the origin.
void overlay_frame() noexcept {
  ImGui::NewFrame();
  ImGui::SetNextWindowPos(ImVec2(0.0F, 0.0F));
  ImGui::SetNextWindowSize(ImVec2(640.0F, 400.0F));
  ImGui::Begin("Scene");
  draw_scene_overlays(ImVec2(0.0F, 0.0F), ImVec2(640.0F, 400.0F));
  ImGui::End();
  ImGui::Render();
}

void check_click_and_overlays() noexcept {
  EditorCamera &camera = editor_session().editorCamera;
  camera.yaw = 0.0F;
  camera.pitch = 0.0F;
  overlay_frame();
  // The gizmo sits in the top-right corner, radius 36 at scale 1, 10 in.
  const ImVec2 centre(640.0F - 10.0F - 36.0F, 10.0F + 36.0F);
  const std::array<OrientationArm, 6> arms = orientation_arms(camera);
  const OrientationArm x = arm_of(arms, 0U, true);
  const float knob = 36.0F * 0.22F;
  const float length = 36.0F - knob - 3.0F;
  const ImVec2 tip(centre.x + (x.x * length), centre.y + (x.y * length));
  g_tests.check(scene_overlay_contains(tip) &&
                    scene_overlay_contains(ImVec2(20.0F, 20.0F)) &&
                    !scene_overlay_contains(ImVec2(320.0F, 200.0F)),
                "the gizmo and the tool rail are overlays; the middle is not");
  ImGuiIO &io = ImGui::GetIO();
  io.AddMousePosEvent(tip.x, tip.y);
  overlay_frame();
  io.AddMouseButtonEvent(ImGuiMouseButton_Left, true);
  overlay_frame();
  io.AddMouseButtonEvent(ImGuiMouseButton_Left, false);
  overlay_frame();
  io.AddMousePosEvent(-100.0F, -100.0F);
  overlay_frame();
  g_tests.check(near(camera.yaw, 1.5707964F) && near(camera.pitch, 0.0F),
                "clicking +X looks at the target from +X");
}

/// Presses and releases the left button at `point`, then moves away.
void click_at(ImVec2 point) noexcept {
  ImGuiIO &io = ImGui::GetIO();
  io.AddMousePosEvent(point.x, point.y);
  overlay_frame();
  io.AddMouseButtonEvent(ImGuiMouseButton_Left, true);
  overlay_frame();
  io.AddMouseButtonEvent(ImGuiMouseButton_Left, false);
  overlay_frame();
  io.AddMousePosEvent(-100.0F, -100.0F);
  overlay_frame();
}

void check_projection_and_2d() noexcept {
  EditorCamera &camera = editor_session().editorCamera;
  camera = EditorCamera{};
  // Turned so no axis end lies within 16 px of the centre, whose knob
  // answers within 7.9 px.
  camera.yaw = 0.6F;
  camera.pitch = 0.4F;
  overlay_frame();
  const ImVec2 centre(640.0F - 10.0F - 36.0F, 10.0F + 36.0F);
  click_at(centre);
  g_tests.check(camera.orthographic && near(camera.yaw, 0.6F),
                "clicking the centre turns the view orthographic, not round");
  // The chip sits 6 px under the gizmo, its segment 4 px inside it.
  const ImVec2 chip(centre.x, centre.y + 36.0F + 6.0F + 4.0F + 5.0F);
  g_tests.check(scene_overlay_contains(chip), "the projection chip is an overlay");
  click_at(chip);
  g_tests.check(!camera.orthographic, "the chip turns it back to perspective");

  // The 2D toggle opens the bottom bar, 10 px in from the image's corner
  // and 4 px inside the bar.
  const ImVec2 toggle(18.0F, 400.0F - 10.0F - 4.0F - 3.0F);
  click_at(toggle);
  g_tests.check(camera.view2D && camera.orthographic &&
                    near(camera.yaw, 0.0F) && near(camera.pitch, 0.0F),
                "the 2D toggle starts a 2D view");
  g_tests.check(!scene_overlay_contains(centre) &&
                    !scene_overlay_contains(chip),
                "a 2D view shows neither the gizmo nor the chip");
  click_at(toggle);
  g_tests.check(!camera.view2D && !camera.orthographic &&
                    near(camera.yaw, 0.6F) && near(camera.pitch, 0.4F),
                "toggling again gives back the 3D view");
  g_tests.check(scene_overlay_contains(centre), "and the gizmo with it");
}

} // namespace

int main() {
  static_cast<void>(engine::core::initialize_logging());
  if (!engine::core::initialize_cvars()) {
    return 96;
  }
  check_arms();
  check_axis_views();
  IMGUI_CHECKVERSION();
  ImGui::CreateContext();
  ImGuiIO &io = ImGui::GetIO();
  io.DisplaySize = ImVec2(1280.0F, 720.0F);
  io.DeltaTime = 1.0F / 60.0F;
  io.IniFilename = nullptr;
  io.ConfigInputTrickleEventQueue = false;
  unsigned char *pixels = nullptr;
  int width = 0;
  int height = 0;
  io.Fonts->GetTexDataAsRGBA32(&pixels, &width, &height);
  register_editor_theme();
  paint_editor_theme();
  check_click_and_overlays();
  check_projection_and_2d();
  ImGui::DestroyContext();
  engine::core::shutdown_cvars();
  engine::core::shutdown_logging();
  return g_tests.finish("editor_orientation_gizmo");
}
