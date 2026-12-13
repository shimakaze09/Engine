// Implements the Scene view's camera drive declared in
// editor_scene_view_camera.h: this frame's mouse and keys into the drag
// state machine, then the drag's step into a flight, an orbit, a pan or
// a zoom of the editor camera by its view mode.

#include "editor_scene_view_camera.h"

#include "editor_scene_overlays.h"
#include "editor_session.h"

#include "engine/editor/editor_camera.h"
#include "imgui.h"
#include "imgui_internal.h"

#include "ImGuizmo.h"

namespace engine::editor {

namespace {

/// This frame's mouse and keys as the Scene view's drag sees them over
/// the image at (imagePos, imageSize); clears the focus-lost flag it
/// consumes.
ViewDragInput scene_drag_input(const ImVec2 &imagePos,
                               const ImVec2 &imageSize) noexcept {
  EditorSession &session = editor_session();
  const ImGuiIO &io = ImGui::GetIO();
  ViewDragInput input{};
  input.canStart = ImGui::IsWindowHovered() && !ImGuizmo::IsUsing() &&
                   !scene_overlay_contains(io.MousePos);
  input.overImage =
      ImRect(imagePos, ImVec2(imagePos.x + imageSize.x,
                              imagePos.y + imageSize.y))
          .Contains(io.MousePos);
  input.altHeld = io.KeyAlt;
  input.rightPressed = ImGui::IsMouseClicked(ImGuiMouseButton_Right);
  input.leftPressed = ImGui::IsMouseClicked(ImGuiMouseButton_Left);
  input.middlePressed = ImGui::IsMouseClicked(ImGuiMouseButton_Middle);
  input.rightDown = ImGui::IsMouseDown(ImGuiMouseButton_Right);
  input.leftDown = ImGui::IsMouseDown(ImGuiMouseButton_Left);
  input.middleDown = ImGui::IsMouseDown(ImGuiMouseButton_Middle);
  input.mouseX = io.MousePos.x;
  input.mouseY = io.MousePos.y;
  input.deltaX = session.sceneMouseDeltaX;
  input.deltaY = session.sceneMouseDeltaY;
  input.cancel =
      session.sceneFocusLost || ImGui::IsKeyPressed(ImGuiKey_Escape, false);
  session.sceneFocusLost = false;
  return input;
}

/// One notch of the wheel this frame: 1, -1 or 0.
int wheel_notch(const ImGuiIO &io) noexcept {
  return (io.MouseWheel > 0.0F) ? 1 : ((io.MouseWheel < 0.0F) ? -1 : 0);
}

/// Flies the Scene camera through this frame of `drag`: the mouse turns
/// it and WASD, Q/E move it.
void fly_scene_camera(const ViewDragStep &drag) noexcept {
  const ImGuiIO &io = ImGui::GetIO();
  const auto axis = [](ImGuiKey plus, ImGuiKey minus) noexcept {
    return (ImGui::IsKeyDown(plus) ? 1 : 0) - (ImGui::IsKeyDown(minus) ? 1 : 0);
  };
  FlyInput fly{};
  fly.lookX = drag.deltaX;
  fly.lookY = drag.deltaY;
  fly.forward = axis(ImGuiKey_W, ImGuiKey_S);
  fly.right = axis(ImGuiKey_D, ImGuiKey_A);
  fly.up = axis(ImGuiKey_E, ImGuiKey_Q);
  fly.boost = io.KeyShift;
  fly.wheel = wheel_notch(io);
  EditorCamera &camera = editor_session().editorCamera;
  const float speedBefore = camera.flySpeed;
  fly_editor_camera(camera, fly, io.DeltaTime);
  if (camera.flySpeed != speedBefore) {
    ImGui::MarkIniSettingsDirty(); // the speed is a saved preference
  }
}

} // namespace

ViewDragStep drive_scene_camera(const ImVec2 &imagePos,
                                const ImVec2 &imageSize) noexcept {
  EditorSession &session = editor_session();
  const ViewDragStep drag = step_view_drag(
      session.sceneDrag, scene_drag_input(imagePos, imageSize));
  if ((drag.active == ViewDragKind::Fly) &&
      editor_camera_flies(session.editorCamera)) {
    fly_scene_camera(drag);
  } else if ((drag.active != ViewDragKind::None) ||
             (ImGui::IsWindowHovered() && !ImGuizmo::IsUsing())) {
    // A right drag that does not fly orbits; with no drag, only the wheel
    // moves the camera.
    update_editor_camera(session.editorCamera, static_cast<int>(drag.deltaX),
                         static_cast<int>(drag.deltaY),
                         wheel_notch(ImGui::GetIO()),
                         (drag.active == ViewDragKind::Orbit) ||
                             (drag.active == ViewDragKind::Fly),
                         drag.active == ViewDragKind::Pan);
  }
  return drag;
}

} // namespace engine::editor
