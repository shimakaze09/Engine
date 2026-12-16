// The editor bridge's registration: the one EditorBridge the editor
// registers, the loading stages handed to it, and whether the game has the
// author's focus. What the editor asks of the runtime's assets lives in
// editor_asset_service.cpp.

#include "engine/runtime/editor_bridge.h"
#include "engine/core/platform.h"

namespace engine::runtime {

namespace {

const EditorBridge *g_editorBridge = nullptr;

} // namespace

/// Sets the requested value for editor bridge.
void set_editor_bridge(const EditorBridge *bridge) noexcept {
  g_editorBridge = bridge;
}

const EditorBridge *editor_bridge() noexcept {
  return g_editorBridge;
}

void present_loading_stage(const EditorBridge *bridge,
                           LoadingStage stage) noexcept {
  if ((bridge != nullptr) && (bridge->present_loading != nullptr)) {
    bridge->present_loading(stage);
  }
}

bool game_has_focus(const EditorBridge *bridge) noexcept {
  if (!core::platform_window_focused()) {
    return false;
  }
  return (bridge == nullptr) ||
         ((bridge->game_has_focus != nullptr) && bridge->game_has_focus());
}

} // namespace engine::runtime
