// Draws the recording side of the Play menu (Record Play, Replay Latest,
// a Replay submenu of the project's recordings) and the toolbar marker
// for a session being recorded or replayed.

#include "editor_play_recording_menu.h"

#include "imgui.h"

#include <cstddef>

#include "editor_facet_menus.h"
#include "editor_facet_tooltip.h"
#include "editor_play_recording.h"
#include "editor_shortcuts.h"
#include "editor_theme.h"
#include "engine/runtime/play_recording.h"

namespace engine::editor {

namespace {

/// Room for the Recordings folder's path.
constexpr std::size_t kMaxPath = 1024U;

} // namespace

void draw_recording_menu_items() noexcept {
  editor_action_menu_item(EditorAction::RecordPlay);
  editor_action_menu_item(EditorAction::ReplayLatest);
  if (!begin_menu("Replay", recorded_play_can_start())) {
    return;
  }
  char directory[kMaxPath] = {};
  const RecordingList list = recordings_directory(directory, sizeof(directory))
                                 ? list_recordings(directory)
                                 : RecordingList{};
  if (list.count == 0U) {
    ImGui::TextDisabled("No recordings yet: Record Play makes one");
  }
  for (std::size_t i = 0U; i < list.count; ++i) {
    if (menu_item(list.names[i])) {
      static_cast<void>(start_replay(list.names[i]));
    }
  }
  if (list.truncated) {
    ImGui::TextDisabled("Older recordings: demoplay <name> in the Log");
  }
  ImGui::EndMenu();
}

bool recording_status_shown() noexcept {
  return runtime::play_recording_active() || runtime::play_replay_active();
}

void draw_recording_status() noexcept {
  const bool recording = runtime::play_recording_active();
  if (!recording && !runtime::play_replay_active()) {
    return;
  }
  if (recording) {
    ImGui::TextColored(theme_tone_color(ThemeTone::Danger), "REC");
    show_item_tooltip("This session is being recorded; Stop saves it to "
                      "the project's Recordings folder");
  } else {
    ImGui::TextColored(theme_tone_color(ThemeTone::Info), "REPLAY");
    show_item_tooltip("This session replays a recording; the Log says "
                      "whether it matched");
  }
}

} // namespace engine::editor
