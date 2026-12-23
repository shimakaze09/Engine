// Declares the material editor panel: scalar/vector params,
// alpha mode, UV transform, and texture-slot pickers for the currently
// open material asset, with undoable live viewport feedback; and the
// greyed summary of a material's shader and textures that the Inspector
// shows under a mesh, as Unity's shows a renderer's material.

#pragma once

#include "engine/renderer/asset_database.h"
#include "engine/renderer/material.h"

namespace engine::editor {

/// Draws the dockable Material editor panel when open (see
/// open_material_editor in editor_material_edit.h); a no-op when closed.
void draw_material_editor_panel() noexcept;

/// Draws a surface's Roughness, Metallic and Opacity sliders, each saying
/// what it does: a material's own, and those a mesh or a foliage patch has
/// itself. True when one changed. Main thread, inside a window.
bool draw_finish_rows(float *roughness, float *metallic,
                      float *opacity) noexcept;

/// Draws `params`'s shading model as a greyed Shader row, and the
/// authored surface it names under it as a greyed Program row: a
/// material shown where it is not edited, as Unity greys a material its
/// Inspector cannot edit. On the current window's property columns. Main
/// thread, inside a window.
void draw_material_shader(const renderer::Material &params) noexcept;

/// Draws a Textures heading and each of `slots`' textures under it,
/// "None" for an empty slot, greyed as draw_material_shader's row is, with
/// the labels the Material Editor gives them. Main thread, inside a
/// window.
void draw_material_textures(const renderer::MaterialTextureSlots &slots) noexcept;

} // namespace engine::editor
