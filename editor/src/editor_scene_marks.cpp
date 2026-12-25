// Implements the Scene view's marks declared in editor_scene_marks.h.

#include "editor_scene_marks.h"

#include "editor_audio_gizmo.h"
#include "editor_collider_gizmo.h"
#include "editor_grid.h"
#include "editor_light_gizmos.h"
#include "editor_panels_viewport.h"
#include "editor_session.h"

#include "engine/editor/camera_frustum_overlay.h"
#include "engine/editor/editor_camera.h"
#include "engine/renderer/camera.h"
#include "engine/renderer/command_buffer.h"
#include "engine/runtime/camera_component_update.h"
#include "engine/runtime/world.h"

namespace engine::editor {

namespace {

/// Queues the frustum of `entity`'s Camera, with the pose and lens it would
/// publish as the game's camera. The shape is the Scene view's, which may
/// differ slightly from the one the game is presented in.
void draw_camera_gizmo(const runtime::World &world, runtime::Entity entity,
                       float alpha, float aspectRatio) noexcept {
  renderer::CameraState pose{};
  if (runtime::camera_component_pose(world, entity, alpha, &pose)) {
    draw_camera_frustum_wireframe(pose, aspectRatio);
  }
}

} // namespace

void queue_scene_marks(float alpha) noexcept {
  renderer::RenderViewDesc view{};
  if (!editor_scene_view(&view)) {
    return;
  }
  const EditorSession &session = editor_session();
  if (session.showGrid) {
    const EditorCamera &orbit = session.editorCamera;
    emit_reference_grid(orbit.target, orbit.distance,
                        orbit.view2D ? GridPlane::Front : GridPlane::Ground);
  }
  const runtime::Entity entity = selected_entity();
  if ((session.world == nullptr) || (entity == runtime::kInvalidEntity)) {
    return;
  }
  const runtime::World &world = *session.world;
  draw_collider_gizmo(world, entity, alpha);
  draw_light_gizmos(world, entity, alpha);
  draw_audio_source_gizmo(world, entity, alpha);
  draw_camera_gizmo(world, entity, alpha,
                    static_cast<float>(view.width) /
                        static_cast<float>(view.height));
}

} // namespace engine::editor
