// Verifies the Log's toolbar (editor/src/editor_panels_console.cpp) on
// headless ImGui frames: it is one row in a panel wide enough for it, and
// a narrow panel moves the filters to a second row rather than cutting
// them off; a
// level segment hides and shows its level's lines; the Collapse, Autoscroll
// and Pause symbols flip the Log's own toggles; the filter button opens the
// channel and this-session filters; typing in the search field sets
// the search text; a level segment shows how many lines it holds; and a
// line reads as its time on the computer's clock, its channel and its
// message, a repeated one with its count; and the Log fits its panel
// whatever its height, its lines scrolling between the toolbar and the
// command line, the panel's own content never taller than the panel.

#if defined(__clang__) && (defined(__x86_64__) || defined(__i386__)) &&        \
    !defined(__PRFCHWINTRIN_H)
#define __PRFCHWINTRIN_H // NOLINT(bugprone-reserved-identifier)
#endif

#include "imgui.h"
#include "imgui_internal.h"

#include <cstring>
#include <memory>
#include <new>
#include <string>

#include "../test_harness.h"
#include "editor_console_capture.h"
#include "editor_panels_console.h"
#include "editor_session.h"
#include "editor_theme.h"
#include "engine/core/console.h"
#include "engine/core/cvar.h"
#include "engine/core/logging.h"
#include "engine/editor/editor.h"
#include "engine/runtime/world.h"

namespace {

using namespace engine::editor;
using engine::runtime::World;

engine::tests::TestContext g_tests;

void check(bool condition, const char *name) noexcept {
  g_tests.check(condition, name);
}

float g_panelWidth = 700.0F;

/// Draws one frame of the Log at a fixed place.
void frame() noexcept {
  ImGui::NewFrame();
  ImGui::SetNextWindowPos(ImVec2(0.0F, 0.0F));
  ImGui::SetNextWindowSize(ImVec2(g_panelWidth, 500.0F));
  draw_console_panel();
  ImGui::Render();
}

ImGuiWindow *log_window() noexcept {
  return ImGui::FindWindowByName(kLogWindow);
}

/// Where the toolbar's item `id` is, found by hovering along the middle of
/// toolbar row `row`; (-1, -1) when no point hovers it.
ImVec2 find_on_toolbar(const char *id, int row = 0) noexcept {
  ImGuiWindow *window = log_window();
  if (window == nullptr) {
    return ImVec2(-1.0F, -1.0F);
  }
  const ImGuiID target = ImGui::GetIDWithSeed(id, nullptr, window->ID);
  const float y = window->ContentRegionRect.Min.y +
                  (ImGui::GetFrameHeight() * 0.5F) +
                  (ImGui::GetFrameHeightWithSpacing() *
                   static_cast<float>(row));
  // Half the smallest toolbar item: none can fall between two samples.
  for (float x = window->Pos.x; x < window->Pos.x + window->Size.x;
       x += 6.0F) {
    ImGui::GetIO().AddMousePosEvent(x, y);
    frame();
    if (GImGui->HoveredId == target) {
      return ImVec2(x, y);
    }
  }
  return ImVec2(-1.0F, -1.0F);
}

void click(ImVec2 at) noexcept {
  ImGuiIO &io = ImGui::GetIO();
  io.AddMousePosEvent(at.x, at.y);
  frame();
  io.AddMouseButtonEvent(ImGuiMouseButton_Left, true);
  frame();
  io.AddMouseButtonEvent(ImGuiMouseButton_Left, false);
  frame();
  io.AddMousePosEvent(-100.0F, -100.0F);
  frame();
}

/// True when Clear, the row's first item, and the filter button, its last,
/// are both on the toolbar row's middle line.
bool one_row() noexcept {
  const ImVec2 clear = find_on_toolbar("Clear");
  const ImVec2 filters = find_on_toolbar("##log_filters");
  return (clear.x >= 0.0F) && (filters.x > clear.x);
}

void check_layout() noexcept {
  check(one_row(), "the toolbar is one row at 700 px");
  g_panelWidth = 480.0F;
  frame();
  check(find_on_toolbar("##log_filters").x < 0.0F &&
            find_on_toolbar("##log_filters", 1).x >= 0.0F &&
            find_on_toolbar("Trace", 1).x >= 0.0F,
        "at 480 px the filters move to a second row, all within the panel");
  g_panelWidth = 700.0F;
  frame();
}

/// Draws two frames of the Log `height` pixels tall, so the second lays
/// out against the first's content size, and reports whether the panel's
/// content overflowed it.
bool fits(float height) noexcept {
  for (int i = 0; i < 2; ++i) {
    ImGui::NewFrame();
    ImGui::SetNextWindowPos(ImVec2(0.0F, 0.0F));
    ImGui::SetNextWindowSize(ImVec2(g_panelWidth, height));
    draw_console_panel();
    ImGui::Render();
  }
  const ImGuiWindow *window = log_window();
  return (window != nullptr) && (window->ScrollMax.y == 0.0F) &&
         !window->ScrollbarY;
}

void check_fits() noexcept {
  check(fits(500.0F), "the Log fits a tall panel with no scroll of its own");
  check(fits(160.0F), "the Log fits a short panel with no scroll of its own");
  frame();
}

void check_levels() noexcept {
  ConsoleFilter &filter = editor_session().console.filter;
  const bool before = filter.showWarning;
  const ImVec2 warn = find_on_toolbar("Warn");
  check(warn.x >= 0.0F, "the level filter has a Warn segment");
  click(warn);
  check(filter.showWarning != before, "clicking Warn hides warnings");
  click(warn);
  check(filter.showWarning == before, "and clicking it again shows them");
  const ImVec2 trace = find_on_toolbar("Trace");
  click(trace);
  check(filter.showTrace, "clicking Trace shows trace lines");
  click(trace);
}

void check_toggles() noexcept {
  ConsolePanelState &console = editor_session().console;
  const bool collapse = console.collapseView;
  click(find_on_toolbar("##log_collapse"));
  check(console.collapseView != collapse, "the Collapse symbol toggles it");
  click(find_on_toolbar("##log_collapse"));
  const bool follow = console.autoScroll;
  click(find_on_toolbar("##log_autoscroll"));
  check(console.autoScroll != follow, "the Autoscroll symbol toggles it");
  click(find_on_toolbar("##log_autoscroll"));
  const bool paused = console.paused;
  click(find_on_toolbar("##log_pause"));
  check(console.paused != paused, "the Pause symbol toggles it");
  click(find_on_toolbar("##log_pause"));
}

void check_filters() noexcept {
  click(find_on_toolbar("##log_filters"));
  frame();
  check(ImGui::IsPopupOpen("log_filters", ImGuiPopupFlags_AnyPopupId),
        "the filter button opens the channel and session filters");
  ImGui::ClosePopupsExceptModals();
  frame();
}

/// One frame's text, as ImGui's log reads it.
std::string logged_frame() noexcept {
  ImGui::NewFrame();
  ImGui::LogToBuffer();
  ImGui::SetNextWindowPos(ImVec2(0.0F, 0.0F));
  ImGui::SetNextWindowSize(ImVec2(g_panelWidth, 500.0F));
  draw_console_panel();
  const std::string text = GImGui->LogBuffer.c_str();
  ImGui::LogFinish();
  ImGui::Render();
  return text;
}

void check_counts_and_lines() noexcept {
  // The search the test before typed would hide the lines.
  editor_session().console.filter.searchText[0] = '\0';
  console_capture_clear();
  engine::core::log_message(engine::core::LogLevel::Warning, "test",
                            "a warning for the log");
  engine::core::log_message(engine::core::LogLevel::Warning, "test",
                            "a warning for the log");
  const std::string text = logged_frame();
  check(text.find("Warn 2") != std::string::npos,
        "the Warn segment counts its two lines");
  check(text.find("Error 1") == std::string::npos &&
            text.find(" Error") != std::string::npos,
        "a level with no lines shows no count");
  check((text.find("test") != std::string::npos) &&
            (text.find("a warning for the log") != std::string::npos) &&
            (text.find("(x2)") != std::string::npos),
        "a line reads as its channel and message, a repeat with its count");
  // The line's time is the computer's clock, HH:MM:SS, not seconds since
  // the editor started.
  const std::size_t level = text.find(" [Warning");
  bool clock = level != std::string::npos && level >= 8U;
  if (clock) {
    const std::string stamp = text.substr(level - 8U, 8U);
    for (std::size_t i = 0U; i < stamp.size(); ++i) {
      const bool colon = (i == 2U) || (i == 5U);
      clock = clock && (colon ? (stamp[i] == ':')
                              : ((stamp[i] >= '0') && (stamp[i] <= '9')));
    }
  }
  check(clock, "a line's time reads HH:MM:SS on the computer's clock");
}

void check_search() noexcept {
  ConsoleFilter &filter = editor_session().console.filter;
  click(find_on_toolbar("##ConsoleSearch"));
  ImGuiIO &io = ImGui::GetIO();
  io.AddInputCharactersUTF8("lantern");
  frame();
  frame();
  check(std::strcmp(filter.searchText, "lantern") == 0,
        "typing in the search field sets the search text");
  filter.searchText[0] = '\0';
  ImGui::ClearActiveID();
  frame();
}

} // namespace

int main() {
  static_cast<void>(engine::core::initialize_logging());
  static_cast<void>(engine::core::initialize_cvars());
  static_cast<void>(engine::core::initialize_console());
  console_capture_initialize();
  static_cast<void>(engine::core::cvar_register_bool(
      "editor.show_log", true, "Toggle the editor Log panel"));
  IMGUI_CHECKVERSION();
  ImGui::CreateContext();
  ImGuiIO &io = ImGui::GetIO();
  io.DisplaySize = ImVec2(1280.0F, 720.0F);
  io.DeltaTime = 1.0F / 60.0F;
  io.IniFilename = nullptr;
  io.ConfigInputTrickleEventQueue = false;
  unsigned char *pixels = nullptr;
  int width = 0;
  int height = 0;
  io.Fonts->GetTexDataAsRGBA32(&pixels, &width, &height);
  register_editor_theme();
  paint_editor_theme();

  std::unique_ptr<World> world(new (std::nothrow) World());
  if (world == nullptr) {
    return 2;
  }
  editor_set_world(world.get());
  engine::core::log_message(engine::core::LogLevel::Warning, "test",
                            "a warning for the log");
  frame();
  frame();

  check_layout();
  check_fits();
  check_levels();
  check_toggles();
  check_filters();
  check_search();
  check_counts_and_lines();

  editor_set_world(nullptr);
  ImGui::DestroyContext();
  console_capture_shutdown();
  engine::core::shutdown_console();
  engine::core::shutdown_cvars();
  engine::core::shutdown_logging();
  return g_tests.finish("editor_log_toolbar");
}
