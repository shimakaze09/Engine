// Declares the marks the Scene view draws among the scene's own geometry: the
// reference grid and, about the selected entity, its collider's outline, its
// lights' ranges and cones, its sound's reach and its camera's frustum.

#pragma once

namespace engine::editor {

/// Queues, as debug lines, the marks of the Scene view this frame draws, about
/// the selected entity as the view shows it `alpha` of the way through the
/// last fixed step. Nothing while no Scene view is shown: the Game view would
/// draw them. Call once a frame, after its scene is collected and before its
/// views are drawn; a line queued later lags one frame behind its object.
void queue_scene_marks(float alpha) noexcept;

} // namespace engine::editor
