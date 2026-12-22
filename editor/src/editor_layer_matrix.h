// The Layer Collision Matrix of Project Settings > Physics: a box for each
// pair of the layers in use, in a triangle named along its left and its
// top.

#pragma once

#include "engine/content/project_document.h"

namespace engine::editor {

/// Draws the matrix of the layers worth showing, the named ones and any
/// that does not collide with every other, on a card, and lets a click on a
/// pair's box say whether the two collide; a line of help while no layer is
/// worth showing. Row names stay in view where the boxes are too many for
/// the page and scroll sideways. UI thread, inside a window.
void draw_layer_matrix(content::ProjectCollisionLayers &layers) noexcept;

} // namespace engine::editor
