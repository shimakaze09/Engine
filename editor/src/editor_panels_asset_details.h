// Declares what the Assets panel shows under a selected asset: its
// labels, its Import Settings and a model source's recorded Contents.

#pragma once

namespace engine::editor {

/// Draws the selected asset's labels, its (or its folder's) Import
/// Settings, which save an edit to the .meta at once, and for a model
/// source its recorded Contents. Main thread, inside the Assets panel's
/// window; `assetPath` is an OS path, and null or empty draws nothing.
void draw_selected_asset_details(const char *assetPath) noexcept;

} // namespace engine::editor
