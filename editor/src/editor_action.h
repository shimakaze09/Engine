// Names the editor's actions: every command that a key chord or a menu item
// can run. What each one does, its label and its chord are the action
// table's (editor_shortcuts.h). It stands below that table so that the
// session can hold an action that waits its turn.

#pragma once

#include <cstdint>

namespace engine::editor {

/// Every editor command reachable from a shortcut or a menu.
enum class EditorAction : std::uint8_t {
  NewScene,
  OpenScene,
  SaveScene,
  SaveSceneAs,
  Exit,
  Undo,
  Redo,
  Copy,
  Paste,
  PasteAsChild,
  Duplicate,
  Delete,
  CreateEmpty,
  CreateEmptyChild,
  Rename,
  GizmoTranslate,
  GizmoRotate,
  GizmoScale,
  GizmoSpace,
  FrameSelected,
  ToggleProjection,
  Toggle2D,
  Screenshot,
  PlayStop,
  Pause,
  Step,
  RecordPlay,
  ReplayLatest,
  ReleaseGameFocus,
  Preferences,
  ResetLayout,
  Count,
};

} // namespace engine::editor
