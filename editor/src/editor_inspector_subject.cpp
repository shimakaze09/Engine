// Implements the Inspector's stand-in frame: which item is the panel's, the
// copy of the selection a field in use belongs to, and what ImGui and the
// number fields keep of an edit that must not reach the next subject.

#include "editor_inspector_subject.h"

#include "imgui.h"
#include "imgui_internal.h"

#include <algorithm>
#include <cstddef>
#include <cstring>

#include "editor_inspector_widgets.h"
#include "engine/runtime/world.h"

namespace engine::editor {

namespace {

/// Whether `window` is the Inspector, a child of it or a popup opened from
/// either.
bool is_inspectors(const ImGuiWindow *window) noexcept {
  const ImGuiWindow *const panel = ImGui::FindWindowByName(kInspectorWindow);
  while ((window != nullptr) && (window != panel)) {
    window = window->ParentWindow;
  }
  return window != nullptr;
}

/// Whether the item ImGui holds active is the Inspector's.
bool active_item_is_inspectors() noexcept {
  const ImGuiContext &g = *GImGui;
  return (g.ActiveId != 0U) && is_inspectors(g.ActiveIdWindow);
}

/// Whether the open popup, or the first of several over each other, is the
/// Inspector's.
bool open_popup_is_inspectors() noexcept {
  const ImGuiContext &g = *GImGui;
  return !g.OpenPopupStack.empty() && is_inspectors(g.OpenPopupStack[0].Window);
}

/// How many entities are selected, 0 once the world they were in is gone.
std::size_t selected_count() noexcept {
  return selection_epoch_valid() ? editor_session().selectedEntityCount : 0U;
}

/// Copies the selection; false, with `out` empty, without the memory for it.
bool copy_selection(SelectionCopy *out) noexcept {
  const EditorSession &session = editor_session();
  std::memcpy(out->assetPath, session.selectedAssetPath,
              sizeof(out->assetPath));
  out->epoch = session.selectionEpoch;
  return out->entities.assign(session.selectedEntities.data(),
                              selected_count());
}

/// Whether `copy` is what is selected now.
bool is_selection(const SelectionCopy &copy) noexcept {
  const EditorSession &session = editor_session();
  if ((std::strcmp(copy.assetPath, session.selectedAssetPath) != 0) ||
      (copy.entities.size() != selected_count())) {
    return false;
  }
  const runtime::Entity *const first = copy.entities.data();
  return copy.entities.empty() ||
         ((copy.epoch == session.selectionEpoch) &&
          std::equal(first, first + copy.entities.size(),
                     session.selectedEntities.data()));
}

/// Whether anything `copy` holds can still be shown.
bool still_there(const SelectionCopy &copy) noexcept {
  if (copy.assetPath[0] != '\0') {
    return true;
  }
  const runtime::World *const world = editor_session().world;
  if ((world == nullptr) || (copy.epoch != world->content_epoch())) {
    return false;
  }
  const runtime::Entity *const first = copy.entities.data();
  return std::any_of(first, first + copy.entities.size(),
                     [world](runtime::Entity entity) noexcept {
                       return world->is_alive(entity);
                     });
}

/// Makes what `copy` holds the selection, but for the entities that are
/// gone.
void select_copy(const SelectionCopy &copy) noexcept {
  const runtime::World *const world = editor_session().world;
  clear_entity_selection();
  select_asset(copy.assetPath);
  for (std::size_t i = 0U; i < copy.entities.size(); ++i) {
    if ((world != nullptr) && world->is_alive(copy.entities[i])) {
      select_entity(copy.entities[i], true);
    }
  }
}

/// Drops what is kept of an edit of `field` until the field is drawn again,
/// which the next subject's field of that id would report as its own.
void forget_edit(ImGuiID field) noexcept {
  ImGuiContext &g = *GImGui;
  if (g.DeactivatedItemData.ID == field) {
    g.DeactivatedItemData.ID = 0U;
  }
  if (g.InputTextDeactivatedState.ID == field) {
    g.InputTextDeactivatedState.ID = 0U;
  }
  drop_typed_value();
}

} // namespace

InspectorSubject::InspectorSubject() noexcept {
  InspectorPanelState &state = editor_session().inspector;
  if (!state.inUse || is_selection(state.usedWith)) {
    return;
  }
  // Nothing has ended the edit yet when a command changed the selection.
  if (active_item_is_inspectors()) {
    ImGui::ClearActiveID();
  }
  if (open_popup_is_inspectors()) {
    ImGui::ClosePopupToLevel(0, false);
  }
  m_ended = state.fieldInUse;
  m_standsIn = still_there(state.usedWith) && copy_selection(&m_aside);
  if (m_standsIn) {
    select_copy(state.usedWith);
  } else {
    forget_edit(m_ended);
  }
  state.inUse = false;
}

InspectorSubject::~InspectorSubject() noexcept {
  if (m_standsIn) {
    select_copy(m_aside);
    forget_edit(m_ended);
  }
}

void note_inspector_field() noexcept {
  InspectorPanelState &state = editor_session().inspector;
  const bool active = active_item_is_inspectors();
  const bool inUse = active || open_popup_is_inspectors();
  // The selection cannot have changed since the frame before: that frame
  // would have stood in for it.
  if (inUse && !state.inUse && !copy_selection(&state.usedWith)) {
    state.inUse = false;
    return;
  }
  state.inUse = inUse;
  state.fieldInUse = active ? GImGui->ActiveId : 0U;
}

} // namespace engine::editor
