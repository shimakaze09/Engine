// Declares what the Inspector shows for a selected asset or folder, as
// Unity's does: a header with its icon, name, type and project path, then
// its labels, its Import Settings, the Reimport of a source the asset
// packer cooks, and a model's recorded Contents.

#pragma once

namespace engine::editor {

/// Draws the asset or folder at `assetPath` (an OS path) in the Inspector:
/// its header, its labels, its (or its folder's) Import Settings, which
/// save an edit to the .meta at once, for a model or a surface its
/// Reimport, and for a model source its recorded Contents. Main thread,
/// inside the Inspector's window; null or empty draws nothing.
void draw_asset_inspector(const char *assetPath) noexcept;

} // namespace engine::editor
