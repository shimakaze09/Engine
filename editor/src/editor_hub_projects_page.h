// The project hub's Projects page: the recent projects as rows, each with
// its badge, its name over its path, when it was last opened and a menu,
// a search over them, and what the page shows with none. A click on a row
// opens the project, as Unity Hub's list does. The page asks; the hub
// (editor_project_hub.h) opens projects and changes pages.

#pragma once

#include <cstddef>
#include <cstdint>

#include "editor_recent_list.h"

namespace engine::editor {

/// What the page keeps between frames.
struct ProjectsPageState final {
  /// What the search field holds; the rows shown hold it in their name or
  /// their path, in any ASCII case.
  char search[128] = {};
};

/// What the author asked for on the page this frame.
enum class ProjectsPageAsk : std::uint8_t {
  None,
  /// The project at ProjectsPageAnswer::path.
  OpenProject,
  /// The Open Project dialog.
  OpenFromDisk,
  /// The New Project page.
  NewProject,
  /// The Samples page.
  Samples,
};

struct ProjectsPageAnswer final {
  ProjectsPageAsk ask = ProjectsPageAsk::None;
  char path[kMaxRecentPathLength] = {};
};

/// Draws the page over the rest of the current window: its title with the
/// search and its actions, `error` (why the last open failed; "" for none),
/// then the rows. `dialogOpen` holds Open... back while its dialog is
/// shown. A row's menu acts itself: it shows the project's folder in the
/// file manager, copies its path and takes it off the list. Main thread,
/// inside a window.
ProjectsPageAnswer draw_projects_page(ProjectsPageState *state,
                                      const char *error,
                                      bool dialogOpen) noexcept;

} // namespace engine::editor
