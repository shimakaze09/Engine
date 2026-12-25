// Declares the Scene view's gizmo for a selected collider: its shape as a
// depth-tested wireframe built from the same world geometry physics
// collides with, so the editor draws what the body collides as.

#pragma once

#include "engine/runtime/world.h"

namespace engine::editor {

/// Queues, as this frame's depth-tested debug lines, the wireframe of the
/// collider on `entity` where its mesh is drawn `alpha` of the way through
/// the last fixed step; nothing when it has no collider, no world transform,
/// or geometry that cannot be built.
void draw_collider_gizmo(const runtime::World &world, runtime::Entity entity,
                         float alpha) noexcept;

} // namespace engine::editor
