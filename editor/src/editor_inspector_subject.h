// Keeps what is typed in the Inspector with what it was typed for.
//
// The Inspector draws the selection, and a field hands its value over when
// it is drawn after its edit ended. A click on another entity, a menu or an
// agent's command changes the selection before that, and the fields of what
// is selected next have the same ImGui ids: they would take the value for
// their own. So in the frame after such a change the Inspector draws what
// it showed once more, and only then turns to the selection.

#pragma once

#include "editor_session.h"

namespace engine::editor {

/// Stands around the Inspector's draw, on the main thread inside a frame.
/// Made, it compares the selection with the one the panel's field in use
/// belongs to. Where they differ, the field's edit ends, a popup it opened
/// closes, and what the panel showed is the selection again until this goes,
/// so that this frame's draw takes the value; an entity that is gone, or no
/// memory to put the selection aside, drops the value instead.
class InspectorSubject final {
public:
  InspectorSubject() noexcept;
  ~InspectorSubject() noexcept;
  InspectorSubject(const InspectorSubject &) = delete;
  InspectorSubject &operator=(const InspectorSubject &) = delete;
  InspectorSubject(InspectorSubject &&) = delete;
  InspectorSubject &operator=(InspectorSubject &&) = delete;

private:
  /// The selection put aside while the last one stands in for it.
  SelectionCopy m_aside{};
  bool m_standsIn = false;
  /// The field whose edit ended here; 0 for none.
  ImGuiID m_ended = 0U;
};

/// Notes whether a field of the Inspector, or a popup it opened, is in use,
/// and with which selection. Once a frame inside the Inspector's window,
/// after its contents.
void note_inspector_field() noexcept;

} // namespace engine::editor
