// Implements the keyboard in the editor's menus (editor_menu_keys.h).

#include "editor_menu_keys.h"

#include "imgui.h"
#include "imgui_internal.h"

namespace engine::editor {

void update_menu_keys() noexcept {
  ImGuiIO &io = ImGui::GetIO();
  const bool wanted = ImGui::GetCurrentContext()->OpenPopupStack.Size > 0;
  const bool running =
      (io.ConfigFlags & ImGuiConfigFlags_NavEnableKeyboard) != 0;
  if (wanted == running) {
    return;
  }
  if (wanted) {
    io.ConfigFlags |= ImGuiConfigFlags_NavEnableKeyboard;
    return;
  }
  io.ConfigFlags &= ~ImGuiConfigFlags_NavEnableKeyboard;
  // The outline the keys left on the last item would otherwise stay on the
  // panel the focus went back to.
  ImGui::SetNavCursorVisible(false);
}

} // namespace engine::editor
