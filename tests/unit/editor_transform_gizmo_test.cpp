// Verifies the Scene view gizmo's configuration (editor_transform_gizmo.h)
// on a headless ImGui frame: with the camera behind the X axis, so that
// +X points away from it, the move gizmo draws every axis along its
// positive direction and never the black hatching ImGuizmo marks a
// flipped axis with. The hatching was seen in the editor as thick black
// dashes along an arrow whenever the view turned past an axis.

#if defined(__clang__) && (defined(__x86_64__) || defined(__i386__)) &&        \
    !defined(__PRFCHWINTRIN_H)
#define __PRFCHWINTRIN_H // NOLINT(bugprone-reserved-identifier)
#endif

#include "imgui.h"

#include "ImGuizmo.h"

#include <cmath>

#include "../test_harness.h"
#include "editor_transform_gizmo.h"

namespace {

engine::tests::TestContext g_tests;

/// A column-major right-handed view matrix from `eye` toward the origin,
/// +Y up, as ImGuizmo reads one.
void look_at_origin(const float eye[3], float out[16]) noexcept {
  float f[3] = {-eye[0], -eye[1], -eye[2]};
  const float fl = std::sqrt((f[0] * f[0]) + (f[1] * f[1]) + (f[2] * f[2]));
  for (float &c : f) {
    c /= fl;
  }
  // s = f x up, up = +Y.
  float s[3] = {-f[2], 0.0F, f[0]};
  const float sl = std::sqrt((s[0] * s[0]) + (s[2] * s[2]));
  s[0] /= sl;
  s[2] /= sl;
  const float u[3] = {(s[1] * f[2]) - (s[2] * f[1]),
                      (s[2] * f[0]) - (s[0] * f[2]),
                      (s[0] * f[1]) - (s[1] * f[0])};
  const float m[16] = {
      s[0], u[0], -f[0], 0.0F, //
      s[1], u[1], -f[1], 0.0F, //
      s[2], u[2], -f[2], 0.0F, //
      -((s[0] * eye[0]) + (s[1] * eye[1]) + (s[2] * eye[2])),
      -((u[0] * eye[0]) + (u[1] * eye[1]) + (u[2] * eye[2])),
      (f[0] * eye[0]) + (f[1] * eye[1]) + (f[2] * eye[2]),
      1.0F};
  for (int i = 0; i < 16; ++i) {
    out[i] = m[i];
  }
}

/// A column-major OpenGL perspective projection: 60 degrees vertical,
/// 4:3, near 0.1, far 100.
void perspective(float out[16]) noexcept {
  const float t = 1.0F / std::tan(0.5236F);
  const float n = 0.1F;
  const float fa = 100.0F;
  const float m[16] = {t / (4.0F / 3.0F), 0.0F, 0.0F, 0.0F,
                       0.0F, t, 0.0F, 0.0F,
                       0.0F, 0.0F, -(fa + n) / (fa - n), -1.0F,
                       0.0F, 0.0F, -(2.0F * fa * n) / (fa - n), 0.0F};
  for (int i = 0; i < 16; ++i) {
    out[i] = m[i];
  }
}

/// How many vertices one frame of the move gizmo at the origin, seen from
/// `eye`, draws in ImGuizmo's hatching colour.
int hatched_vertices(const float eye[3]) noexcept {
  float view[16] = {};
  float projection[16] = {};
  look_at_origin(eye, view);
  perspective(projection);
  float model[16] = {1.0F, 0.0F, 0.0F, 0.0F, 0.0F, 1.0F, 0.0F, 0.0F,
                     0.0F, 0.0F, 1.0F, 0.0F, 0.0F, 0.0F, 0.0F, 1.0F};
  ImGui::NewFrame();
  ImGuizmo::BeginFrame();
  ImGui::SetNextWindowPos(ImVec2(0.0F, 0.0F));
  ImGui::SetNextWindowSize(ImVec2(640.0F, 480.0F));
  ImGui::Begin("View");
  ImDrawList *list = ImGui::GetWindowDrawList();
  ImGuizmo::SetDrawlist(list);
  ImGuizmo::SetOrthographic(false);
  ImGuizmo::SetRect(0.0F, 0.0F, 640.0F, 480.0F);
  static_cast<void>(ImGuizmo::Manipulate(view, projection,
                                         ImGuizmo::TRANSLATE,
                                         ImGuizmo::WORLD, model));
  const ImU32 hatch = ImGui::ColorConvertFloat4ToU32(
      ImGuizmo::GetStyle().Colors[ImGuizmo::HATCHED_AXIS_LINES]);
  int count = 0;
  for (const ImDrawVert &vertex : list->VtxBuffer) {
    count += (vertex.col == hatch) ? 1 : 0;
  }
  ImGui::End();
  ImGui::Render();
  return count;
}

} // namespace

int main() {
  IMGUI_CHECKVERSION();
  ImGui::CreateContext();
  ImGuiIO &io = ImGui::GetIO();
  io.DisplaySize = ImVec2(640.0F, 480.0F);
  io.DeltaTime = 1.0F / 60.0F;
  io.IniFilename = nullptr;
  unsigned char *pixels = nullptr;
  int width = 0;
  int height = 0;
  io.Fonts->GetTexDataAsRGBA32(&pixels, &width, &height);

  engine::editor::configure_transform_gizmo(1.0F);
  // Behind and above +X, +Y and +Z alike: each axis points away from the
  // camera in turn, the view ImGuizmo flips them for.
  const float behindX[3] = {-4.0F, 1.5F, 2.5F};
  const float behindAll[3] = {-3.0F, -2.0F, -3.5F};
  g_tests.check(hatched_vertices(behindX) == 0,
                "a camera behind +X sees no hatched axis");
  g_tests.check(hatched_vertices(behindAll) == 0,
                "a camera behind every axis sees no hatched axis");

  ImGui::DestroyContext();
  return g_tests.finish("editor_transform_gizmo");
}
