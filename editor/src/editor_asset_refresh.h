// Declares when the editor takes in what changed in the open project's asset
// folder outside it: files copied, moved, renamed or written with another
// program. It looks when its window gets the focus back, as Unity and Godot
// do, and when an author or an agent asks. A change it finds by itself is
// taken in once the folder has stayed as it is for a moment, since a model
// copied without its .meta yet would be given another identity than the one
// it comes with. Taking a change in gives new files an identity, brings the
// catalog and what the editor keeps by path up to date
// (runtime/project_assets.h, editor_asset_move_follow.h) and lists the folder
// again, from which the imports of new sources follow
// (editor_asset_imports.h). One call a frame drives all of it, with the
// reimport queue. asset_refresh and asset_import_status give an agent the
// same (decision 0027).

#pragma once

#include <cstdint>

namespace engine::editor {

/// Notes what the asset folder holds, for the project's opening to call just
/// before it identifies and catalogues the files there: whatever changes from
/// then on, a file copied in while the rest loads among it, is found by the
/// look of the first frame. Main thread.
void note_assets_before_opening() noexcept;

/// Has the next frame that can look for files changed outside the editor: its
/// window got the focus back. A scene that plays, or a mouse button that is
/// down, puts it off until neither is. The imports that are left wait while a
/// change it found settles.
void look_for_asset_changes() noexcept;

/// Takes the asset folder in on the next frame, as it is then, for an author
/// who asked, whether or not the scene plays; after the cook that is running.
/// Imports that failed are tried again.
void request_asset_refresh() noexcept;

/// Runs the project's asset work for one frame: advances the reimport queue,
/// takes in a change of the asset folder that is due, keeps the asset index
/// up with what was cooked, starts the next import, none while the scene
/// plays, and once none is left logs which assets documents use though their
/// file is gone. The first call with a project looks for what changed since it
/// was opened, and lists its folder. `nowNs` is core::platform_ticks_ns. Main
/// thread, once a frame, between frames of the interface.
void update_project_assets(std::uint64_t nowNs) noexcept;

/// Registers asset_refresh, which takes the asset folder in at once, prints
/// what it found, what it had to leave and which assets are used though their
/// file is gone, and returns how many sources wait to be imported; and
/// asset_import_status, which returns "importing", "paused", "no_packer" or
/// "idle" and prints the counts and the failed sources. False when the console
/// refuses either.
bool register_asset_refresh_commands() noexcept;

} // namespace engine::editor
