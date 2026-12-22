// Verifies the editor's stored preferences (editor_preference_store.h)
// through ImGui's own layout file text, as a session writes it and the next
// one reads it: what is as it came writes no line for a panel or the
// interface scale; what an author changed, and the scale the layout's sizes
// are for, reads back the same and is written again byte for byte; and a value
// a preference cannot hold, or a line for a panel this build does not have,
// changes nothing.

#include "editor_ui_fixture.h"

#include <cstdio>
#include <cstring>
#include <string>

#include "../test_harness.h"
#include "editor_look.h"
#include "editor_panel_windows.h"
#include "editor_panels_diagnostics.h"
#include "editor_preference_store.h"
#include "editor_session.h"

namespace {

using namespace engine::editor;
using engine::tests::EditorUi;
using engine::tests::holds;

engine::tests::TestContext g_tests;

void check(bool condition, const char *name) noexcept {
  g_tests.check(condition, name);
}

/// The preferences as a session's end writes them.
std::string written() {
  char section[1024] = {};
  const std::size_t size = editor_preferences_section(section, sizeof(section));
  return std::string(section, size);
}

/// Reads `lines` of the section as a session's start reads them.
void read(const std::string &lines) {
  const std::string stored = "[EnginePreferences][Editor]\n" + lines;
  ImGui::LoadIniSettingsFromMemory(stored.c_str(), stored.size());
}

/// Puts the preferences this suite changes back to how they came.
void restore_defaults() noexcept {
  set_interface_scale(1.0F);
  editor_session().layoutScale = LayoutScaleState{};
  editor_session().showGrid = true;
  editor_session().gizmoWorldSpace = false;
  for (std::size_t i = 0U; i < kEditorPanelCount; ++i) {
    const PanelWindow &panel = panel_window(static_cast<EditorPanel>(i));
    static_cast<void>(
        engine::core::cvar_set_bool(panel.cvar, panel.shownByDefault));
  }
}

void check_untouched() {
  restore_defaults();
  const std::string section = written();
  check(!section.empty() && !holds(section, "Panel.") &&
            !holds(section, "InterfaceScale") && !holds(section, "LayoutScale"),
        "panels and a scale left as they came are not written");
}

void check_round_trip() {
  restore_defaults();
  set_interface_scale(1.25F);
  editor_session().layoutScale.scale = 1.5F;
  editor_session().showGrid = false;
  editor_session().gizmoWorldSpace = true;
  static_cast<void>(engine::core::cvar_set_bool("editor.show_profiler", true));
  static_cast<void>(engine::core::cvar_set_bool("editor.show_log", false));
  const std::string section = written();
  check(holds(section, "InterfaceScale=1.25\n") &&
            holds(section, "LayoutScale=1.5\n") &&
            holds(section, "Panel.Profiler=1\n") &&
            holds(section, "Panel.Log=0\n") && !holds(section, "Panel.Assets"),
        "what was changed has a line, a panel's only where it was");
  restore_defaults();
  ImGui::LoadIniSettingsFromMemory(section.c_str(), section.size());
  check((interface_scale() == 1.25F) &&
            (editor_session().layoutScale.scale == 1.5F) &&
            !editor_session().showGrid && editor_session().gizmoWorldSpace &&
            panel_shown(EditorPanel::Profiler) &&
            !panel_shown(EditorPanel::Log) && panel_shown(EditorPanel::Assets),
        "the next session has it as it was left");
  check(written() == section, "and writes the same again");
}

void check_refused() {
  for (const char *line :
       {"InterfaceScale=0\n", "InterfaceScale=large\n", "LayoutScale=-1\n",
        "Panel.Log=2\n", "Panel.Log=\n", "Panel.Teapot=0\n", "ShowGrid=no\n",
        "GizmoSpace=Sideways\n", "NotAPreference=1\n", "no value at all\n"}) {
    restore_defaults();
    const std::string before = written();
    read(line);
    if (written() != before) {
      std::fprintf(stderr, "  taken: %s", line);
    }
    check(written() == before, "a line that cannot be read changes nothing");
  }
}

} // namespace

int main() {
  EditorUi ui(1280.0F, 720.0F);
  if (!ui.ready()) {
    return 2;
  }
  register_panel_cvars();
  register_look_cvars();
  register_stats_cvars();
  register_preference_store();
  check_untouched();
  check_round_trip();
  check_refused();
  return g_tests.finish("editor_preference_store");
}
