// Verifies the editor's window as the author arranges it, headless, through
// the production bars, menus, dock space and panel table (#959): the first
// launch gives each panel its place and the Scene view the keyboard, also
// when the window starts minimized; the Window menu lists every panel,
// closes one that is on screen and brings a closed one back where it was,
// and one opened by its console variable comes to the front too; Reset
// Layout puts a layout pulled apart back as it first was, the running game's
// view staying in front, and the layout file then holds it; a stored layout
// opens with the front tabs it had and its view in use, which a menu opened
// and left does not change; a minimized window leaves every panel its size
// (#1633); an error logged before the first frame counts as unseen until the
// Log is brought to the front; Rename brings the Entities panel to the front
// of the tab over it; and a new interface scale sizes the sides, the
// floating windows, open or not, and the floating groups, and the old one
// gives their sizes back, also after one so large that they were cut to the
// window; the layout file says which scale its sizes are for, so opened at
// another they are sized once, and one that does not say so is left alone.
// An asset's editor first opens clear of the Inspector and Preferences in
// the middle, unless the caller has asked for a place or a size.

#include "editor_ui_fixture.h"

#include <algorithm>
#include <array>
#include <cmath>
#include <cstdio>
#include <memory>
#include <new>
#include <string>

#include "../test_harness.h"
#include "editor_chrome.h"
#include "editor_console_capture.h"
#include "editor_entity_rename.h"
#include "editor_look.h"
#include "editor_menu_keys.h"
#include "editor_panel_windows.h"
#include "editor_panels_console.h"
#include "editor_preferences.h"
#include "editor_session.h"
#include "editor_shortcuts.h"
#include "editor_window_frame.h"

#include "engine/core/logging.h"
#include "engine/editor/editor.h"
#include "engine/runtime/world.h"

namespace {

using namespace engine::editor;
using engine::tests::EditorUi;
using engine::tests::holds;

engine::tests::TestContext g_tests;

constexpr float kWidth = 1280.0F;
constexpr float kHeight = 800.0F;

void check(bool condition, const char *name) noexcept {
  g_tests.check(condition, name);
}

/// Draws the window as the editor does each frame: its bars, the dock
/// space, every open panel, the Log with its lines and the others with
/// nothing in them, and the focus one asked for.
void draw_window() noexcept {
  draw_top_bar();
  draw_status_bar();
  static_cast<void>(draw_dock_space());
  for (std::size_t i = 0U; i < kEditorPanelCount; ++i) {
    const auto panel = static_cast<EditorPanel>(i);
    if (panel == EditorPanel::Log) {
      draw_console_panel();
    } else if (begin_panel(panel)) {
      ImGui::End();
    }
  }
  apply_panel_focus();
  update_menu_keys();
}

/// One start of the editor's window: the console variables and the layout
/// file's sections as the editor registers them, `layout`, the file's text,
/// read before the first frame, which is drawn at the scale it asks for,
/// and the frames a dock space takes to settle, the first ones minimized
/// when `minimized`.
class WindowRun final {
public:
  explicit WindowRun(const std::string &layout, bool minimized = false)
      : m_ui(kWidth, kHeight, engine::tests::UiFont::Editor) {
    register_panel_cvars();
    register_editor_preferences();
    register_window_frame();
    editor_session().layoutScale = LayoutScaleState{};
    ImGui::GetIO().ConfigFlags |= ImGuiConfigFlags_DockingEnable;
    ImGui::LoadIniSettingsFromMemory(layout.c_str(), layout.size());
    refresh_editor_scale();
    if (minimized) {
      minimize();
    }
    settle();
  }

  EditorUi &ui() noexcept { return m_ui; }

  void settle() {
    for (int i = 0; i < 4; ++i) {
      static_cast<void>(m_ui.frame(draw_window));
    }
  }

  /// Draws a few frames as the window's are drawn while it is minimized,
  /// then gives the window its size back.
  void minimize() {
    ImGuiIO &io = ImGui::GetIO();
    for (int i = 0; i < 4; ++i) {
      // What the SDL backend reports for a minimized window.
      io.DisplaySize = ImVec2(0.0F, 0.0F);
      keep_size_while_minimized();
      static_cast<void>(m_ui.frame(draw_window));
    }
    io.DisplaySize = ImVec2(kWidth, kHeight);
  }

private:
  EditorUi m_ui;
};

std::string layout_file() {
  std::size_t size = 0U;
  const char *text = ImGui::SaveIniSettingsToMemory(&size);
  return std::string(text, size);
}

/// Where a panel is: its dock's rectangle, and whether its tab is in front
/// there.
struct Place final {
  bool shown = false;
  bool front = false;
  ImVec2 pos{};
  ImVec2 size{};
};

Place place_of(EditorPanel panel) noexcept {
  Place place{};
  place.shown = panel_shown(panel);
  const ImGuiWindow *const window =
      ImGui::FindWindowByName(panel_window(panel).name);
  if (place.shown && (window != nullptr) && (window->DockNode != nullptr)) {
    place.front = window->DockTabIsVisible;
    place.pos = window->DockNode->Pos;
    place.size = window->DockNode->Size;
  }
  return place;
}

/// The layout file keeps whole pixels, so a place read from it may be one
/// off.
bool same_spot(const Place &a, const Place &b) noexcept {
  const auto near_to = [](ImVec2 p, ImVec2 q) noexcept {
    return (std::fabs(p.x - q.x) <= 1.0F) && (std::fabs(p.y - q.y) <= 1.0F);
  };
  return near_to(a.pos, b.pos) && near_to(a.size, b.size);
}

using Places = std::array<Place, kEditorPanelCount>;

Places all_places() noexcept {
  Places places{};
  for (std::size_t i = 0U; i < kEditorPanelCount; ++i) {
    places[i] = place_of(static_cast<EditorPanel>(i));
  }
  return places;
}

bool same_places(const Places &a, const Places &b) noexcept {
  return std::equal(a.begin(), a.end(), b.begin(),
                    [](const Place &p, const Place &q) noexcept {
                      return (p.shown == q.shown) && (p.front == q.front) &&
                             same_spot(p, q);
                    });
}

/// Whether `panel` is the window in use, which the keyboard goes to.
bool in_use(EditorPanel panel) noexcept {
  const ImGuiWindow *const window = GImGui->NavWindow;
  return (window != nullptr) &&
         (std::string(window->RootWindow->Name) == panel_window(panel).name);
}

/// Opens the menu bar's menu that lists `row`, trying along the bar, and
/// returns its rectangle; an empty one when no menu does.
ImRect open_menu_with(EditorUi &ui, const char *row) {
  for (float x = 50.0F; x < 320.0F; x += 10.0F) {
    static_cast<void>(ui.click(ImVec2(x, 14.0F), draw_window));
    const std::string text = ui.frame(draw_window);
    const auto &open = GImGui->OpenPopupStack;
    if (!open.empty() && (open.back().Window != nullptr) && holds(text, row)) {
      return open.back().Window->Rect();
    }
    static_cast<void>(ui.press(ImGuiKey_Escape, draw_window));
    static_cast<void>(ui.frame(draw_window));
  }
  return ImRect();
}

/// The middle of `menu`'s `row`th item from its top.
ImVec2 menu_row(const ImRect &menu, std::size_t row) noexcept {
  const float step = ImGui::GetFontSize() + ImGui::GetStyle().ItemSpacing.y;
  return ImVec2(menu.GetCenter().x, menu.Min.y +
                                        ImGui::GetStyle().WindowPadding.y +
                                        (ImGui::GetFontSize() * 0.5F) +
                                        (step * static_cast<float>(row)));
}

/// Chooses `panel`'s row of the Window menu.
void choose_panel(WindowRun &run, EditorPanel panel) {
  const ImRect menu = open_menu_with(run.ui(), "Reset Layout");
  check(menu.GetWidth() > 0.0F, "the bar has a Window menu");
  static_cast<void>(run.ui().click(
      menu_row(menu, static_cast<std::size_t>(panel)), draw_window));
  run.settle();
}

void check_first_launch(const Places &places) noexcept {
  const auto at = [&places](EditorPanel panel) noexcept -> const Place & {
    return places[static_cast<std::size_t>(panel)];
  };
  const Place &scene = at(EditorPanel::Scene);
  const Place &entities = at(EditorPanel::Entities);
  const Place &inspector = at(EditorPanel::Inspector);
  const Place &assets = at(EditorPanel::Assets);
  check(scene.front && at(EditorPanel::Game).shown &&
            !at(EditorPanel::Game).front &&
            same_spot(scene, at(EditorPanel::Game)),
        "the two views share the centre, the Scene view in front");
  check((entities.pos.x < scene.pos.x) &&
            (std::fabs((entities.size.x / kWidth) - 0.2F) < 0.01F),
        "Entities has a fifth of the window at the left");
  check((inspector.pos.x > scene.pos.x) && (inspector.size.x >= 340.0F),
        "the Inspector is at the right, wide enough for its rows");
  check(assets.front && (assets.pos.y > scene.pos.y) &&
            same_spot(assets, at(EditorPanel::Log)) &&
            !at(EditorPanel::Log).front,
        "Assets is under the views, over the Log");
  check(!at(EditorPanel::Rendering).shown && !at(EditorPanel::Profiler).shown,
        "the tools opened for a while are closed");
  check(in_use(EditorPanel::Scene), "the Scene view has the keyboard");
}

void check_window_menu(WindowRun &run) {
  static_cast<void>(open_menu_with(run.ui(), "Reset Layout"));
  const std::string menu = run.ui().frame(draw_window);
  std::size_t listed = 0U;
  for (std::size_t i = 0U; i < kEditorPanelCount; ++i) {
    listed +=
        holds(menu, panel_window(static_cast<EditorPanel>(i)).name) ? 1U : 0U;
  }
  check(listed == kEditorPanelCount, "the Window menu lists every panel");
  static_cast<void>(run.ui().press(ImGuiKey_Escape, draw_window));

  const Place before = place_of(EditorPanel::Entities);
  choose_panel(run, EditorPanel::Entities);
  check(!panel_on_screen(EditorPanel::Entities),
        "choosing a panel on screen closes it");
  choose_panel(run, EditorPanel::Entities);
  const Place after = place_of(EditorPanel::Entities);
  check(after.shown && after.front && same_spot(before, after) &&
            in_use(EditorPanel::Entities),
        "choosing a closed one brings it back where it was, in use");
}

/// An agent opens a panel by its console variable.
void check_shown_by_its_variable(WindowRun &run) {
  static_cast<void>(engine::core::cvar_set_bool(
      panel_window(EditorPanel::Profiler).cvar, true));
  run.settle();
  check(place_of(EditorPanel::Profiler).front &&
            same_spot(place_of(EditorPanel::Profiler),
                      place_of(EditorPanel::Assets)),
        "a panel opened by its variable comes to the front of its place");
}

/// Takes the Inspector out of its dock into the middle of the window,
/// closes Entities and brings the Game view and the Log to the front.
void pull_apart(WindowRun &run) {
  ImGui::DockBuilderDockWindow(kInspectorWindow, 0U);
  ImGui::SetWindowPos(kInspectorWindow, ImVec2(300.0F, 200.0F));
  ImGui::SetWindowSize(kInspectorWindow, ImVec2(300.0F, 200.0F));
  hide_panel(EditorPanel::Entities);
  show_panel(EditorPanel::Game);
  run.settle();
  show_panel(EditorPanel::Log);
  run.settle();
}

void check_reset(WindowRun &run, const Places &first) {
  pull_apart(run);
  check(!same_places(all_places(), first), "the layout is pulled apart");
  const ImRect menu = open_menu_with(run.ui(), "Reset Layout");
  const ImVec2 last(menu.GetCenter().x, menu.Max.y -
                                            ImGui::GetStyle().WindowPadding.y -
                                            (ImGui::GetFontSize() * 0.5F));
  static_cast<void>(run.ui().click(last, draw_window));
  run.settle();
  check(same_places(all_places(), first) && in_use(EditorPanel::Scene),
        "Reset Layout puts every panel back as at the first launch");

  editor_session().playState = PlayState::Playing;
  request_layout_reset();
  run.settle();
  check(in_use(EditorPanel::Game) && place_of(EditorPanel::Game).front,
        "a reset in Play leaves the running game in front and in use");
  editor_session().playState = PlayState::Stopped;
  request_layout_reset();
  run.settle();
}

/// Starts from `stored`, the file a session left with the Game view in
/// front and its panels at `left`.
void check_stored_front(const std::string &stored, const Places &left) {
  WindowRun run(stored);
  const Places before = all_places();
  check(same_places(before, left) && in_use(EditorPanel::Game),
        "a stored layout opens as it was left, its own view in use");
  check(open_menu_with(run.ui(), "Undo").GetWidth() > 0.0F,
        "the Edit menu opens");
  static_cast<void>(run.ui().press(ImGuiKey_Escape, draw_window));
  run.settle();
  check(same_places(all_places(), before) && in_use(EditorPanel::Game),
        "a menu opened and left changes no tab");
}

/// The key pressed in the Scene view, the tree behind the Assets' tab.
void check_rename_brings_the_tree() {
  WindowRun run("");
  const std::unique_ptr<engine::runtime::World> world(
      new (std::nothrow) engine::runtime::World());
  if (world == nullptr) {
    g_tests.fail("a World for the entity to rename");
    return;
  }
  editor_set_world(world.get());
  select_entity(world->create_scene_object(), false);
  ImGui::DockBuilderDockWindow(
      panel_window(EditorPanel::Entities).name,
      ImGui::FindWindowByName(panel_window(EditorPanel::Assets).name)->DockId);
  run.settle();
  show_panel(EditorPanel::Assets);
  run.settle();
  check(place_of(EditorPanel::Assets).front &&
            same_spot(place_of(EditorPanel::Entities),
                      place_of(EditorPanel::Assets)) &&
            !panel_on_screen(EditorPanel::Entities),
        "the tree is behind another panel's tab");
  check(run_editor_action(EditorAction::Rename), "Rename starts");
  run.settle();
  check(place_of(EditorPanel::Entities).front,
        "and brings the tree, whose row it types in, to the front");
  cancel_entity_rename();
  clear_entity_selection();
  editor_set_world(nullptr);
}

void check_minimized(WindowRun &run) {
  const Places before = all_places();
  run.minimize();
  run.settle();
  check(same_places(all_places(), before),
        "a window minimized and brought back leaves its panels as they were");
}

/// The Log starts behind Assets, where ImGui begins it once before the tabs
/// are laid out.
void check_unseen_problems() {
  check(engine::core::initialize_logging(), "logging starts");
  console_capture_initialize();
  engine::core::log_message(engine::core::LogLevel::Error, "test", "early");
  {
    WindowRun run("");
    check(console_capture_unseen_error_count() == 1U,
          "an error from before the first frame waits to be seen");
    show_panel(EditorPanel::Log);
    run.settle();
    check(console_capture_unseen_error_count() == 0U,
          "and has been once the Log is in front");
  }
  console_capture_shutdown();
  engine::core::shutdown_logging();
}

/// Whether `rect` is `width` by `height` about the middle of `about`, a
/// pixel off at most, as window places are whole pixels.
bool sized_about(const ImRect &rect, float width, float height,
                 const ImRect &about) noexcept {
  const ImVec2 middle = rect.GetCenter();
  const ImVec2 was = about.GetCenter();
  return (std::fabs(rect.GetWidth() - width) <= 1.0F) &&
         (std::fabs(rect.GetHeight() - height) <= 1.0F) &&
         (std::fabs(middle.x - was.x) <= 1.0F) &&
         (std::fabs(middle.y - was.y) <= 1.0F);
}

ImRect stored_window(const char *name) noexcept {
  const ImGuiWindowSettings *const stored =
      ImGui::FindWindowSettingsByID(ImHashStr(name));
  if (stored == nullptr) {
    return ImRect();
  }
  const ImVec2 at(stored->Pos.x, stored->Pos.y);
  return ImRect(at, ImVec2(at.x + stored->Size.x, at.y + stored->Size.y));
}

/// Two windows of the author's own beside the panels: one that is open, and
/// one the layout file alone knows.
constexpr const char *kFloating =
    "[Window][Notes]\nPos=300,200\nSize=400,300\nCollapsed=0\n\n"
    "[Window][Closed]\nPos=500,300\nSize=200,100\nCollapsed=0\n\n";

void draw_window_and_notes() noexcept {
  draw_window();
  ImGui::Begin("Notes");
  ImGui::End();
}

/// Gives the interface `scale`, as Preferences does, and draws until the
/// layout has followed.
void set_scale(WindowRun &run, float scale) {
  set_interface_scale(scale);
  refresh_editor_scale();
  for (int i = 0; i < 3; ++i) {
    static_cast<void>(run.ui().frame(draw_window_and_notes));
  }
}

void check_scaled() {
  WindowRun run(kFloating);
  static_cast<void>(run.ui().frame(draw_window_and_notes));
  const ImRect notes = ImGui::FindWindowByName("Notes")->Rect();
  const ImRect closed = stored_window("Closed");
  const float side = place_of(EditorPanel::Entities).size.x;
  const float under = place_of(EditorPanel::Assets).size.y;
  set_scale(run, 1.5F);
  check(sized_about(ImGui::FindWindowByName("Notes")->Rect(), 600.0F, 450.0F,
                    notes) &&
            sized_about(stored_window("Closed"), 300.0F, 150.0F, closed),
        "a larger scale sizes a floating window, open or not, in its place");
  check(std::fabs(place_of(EditorPanel::Entities).size.x - (side * 1.5F)) <=
            1.0F,
        "and the sides with it");

  set_scale(run, 3.0F);
  const ImRect most = ImGui::FindWindowByName("Notes")->Rect();
  check((most.Min.x >= 0.0F) && (most.Min.y >= 0.0F) &&
            (most.Max.x <= kWidth) && (most.Max.y <= kHeight),
        "a window that would outgrow the editor's is cut to it");
  check(place_of(EditorPanel::Scene).size.x > (kWidth * 0.25F),
        "and the sides leave the views their room");

  set_scale(run, 1.0F);
  check(
      sized_about(ImGui::FindWindowByName("Notes")->Rect(), 400.0F, 300.0F,
                  notes) &&
          sized_about(stored_window("Closed"), 200.0F, 100.0F, closed) &&
          (std::fabs(place_of(EditorPanel::Entities).size.x - side) <= 1.0F) &&
          (std::fabs(place_of(EditorPanel::Assets).size.y - under) <= 1.0F),
      "the scale taken back gives each its size back, cut or not");
}

/// ImGui's own scaling of a style cuts a line of a pixel to none.
void check_lines_of_a_small_scale() {
  WindowRun run("");
  set_scale(run, 0.5F);
  const ImGuiStyle &style = ImGui::GetStyle();
  check((style.DockingSeparatorSize >= 1.0F) &&
            (style.PopupBorderSize >= 1.0F) && (style.MouseCursorScale >= 1.0F),
        "at the smallest scale a line is still a pixel thick");
  set_scale(run, 1.0F);
}

/// Two windows docked side by side in a group of their own share its size.
void check_scaled_group() {
  WindowRun run("");
  const auto draw = []() noexcept {
    draw_window_and_notes();
    ImGui::Begin("More");
    ImGui::End();
  };
  const ImGuiID group = ImGui::DockBuilderAddNode();
  ImGui::DockBuilderSetNodePos(group, ImVec2(300.0F, 200.0F));
  ImGui::DockBuilderSetNodeSize(group, ImVec2(400.0F, 300.0F));
  ImGuiID left = 0U;
  ImGuiID right = 0U;
  ImGui::DockBuilderSplitNode(group, ImGuiDir_Left, 0.5F, &left, &right);
  ImGui::DockBuilderDockWindow("Notes", left);
  ImGui::DockBuilderDockWindow("More", right);
  ImGui::DockBuilderFinish(group);
  for (int i = 0; i < 3; ++i) {
    static_cast<void>(run.ui().frame(draw));
  }
  const ImRect before = ImGui::DockBuilderGetNode(group)->Rect();
  set_interface_scale(1.5F);
  refresh_editor_scale();
  for (int i = 0; i < 3; ++i) {
    static_cast<void>(run.ui().frame(draw));
  }
  check(sized_about(before, 400.0F, 300.0F, before) &&
            sized_about(ImGui::DockBuilderGetNode(group)->Rect(), 600.0F,
                        450.0F, before),
        "a floating group of panels takes a new scale in its place");
  const float half = ImGui::FindWindowByName("Notes")->Size.x;
  check(std::fabs(half - ImGui::FindWindowByName("More")->Size.x) <= 1.0F,
        "and its panels keep their shares of it");
  set_scale(run, 1.0F);
}

/// `text` with the line that sets the interface scale taken out, which
/// leaves the layout to the display's own.
std::string without_interface_scale(std::string text) {
  const std::size_t at = text.find("InterfaceScale=");
  if (at != std::string::npos) {
    text.erase(at, (text.find('\n', at) + 1U) - at);
  }
  return text;
}

/// A layout left on a display at one scale and opened on one at another, as
/// a laptop's is on its own screen after a larger one's.
void check_layout_of_another_scale() {
  std::string atLarge;
  Places small{};
  {
    WindowRun run("");
    small = all_places();
    // A scale at which no side is cut to the room it has.
    set_interface_scale(1.25F);
    refresh_editor_scale();
    run.settle();
    atLarge = without_interface_scale(layout_file());
  }
  check(holds(atLarge, "LayoutScale=1.25\n"),
        "the layout file says which scale its sizes are for");
  std::string again;
  {
    WindowRun run(atLarge);
    check(same_places(all_places(), small),
          "opened at another scale, it is sized for that one");
    again = layout_file();
  }
  check(holds(again, "LayoutScale=1\n"), "which it then says");
  {
    WindowRun run(again);
    check(same_places(all_places(), small),
          "so it is not sized again the next time");
  }
  WindowRun unsaid(std::string("[EnginePreferences][Editor]\n"
                               "InterfaceScale=1.5\n\n") +
                   kFloating);
  static_cast<void>(unsaid.ui().frame(draw_window_and_notes));
  const ImRect notes = ImGui::FindWindowByName("Notes")->Rect();
  check((editor_session().uiScale == 1.5F) &&
            sized_about(notes, 400.0F, 300.0F, notes),
        "a file that does not say so keeps the sizes it has");
}

/// Where a window opens the first time, with nothing or a corner and a size
/// asked for before its default place.
struct FirstPlace final {
  void (*defaultPlace)(ImVec2 size) noexcept;
  const char *window;
  bool asked;

  void operator()() const {
    draw_window();
    if (asked) {
      ImGui::SetNextWindowPos(ImVec2(16.0F, 40.0F));
      ImGui::SetNextWindowSize(ImVec2(300.0F, 200.0F));
    }
    defaultPlace(ImVec2(420.0F, 360.0F));
    ImGui::Begin(window);
    ImGui::End();
  }
};

/// The window that `place` opens, in its second frame.
ImRect first_place(WindowRun &run, const FirstPlace &place) {
  static_cast<void>(run.ui().frame(place));
  static_cast<void>(run.ui().frame(place));
  return ImGui::FindWindowByName(place.window)->Rect();
}

void check_first_place() {
  WindowRun run("");
  const ImRect beside =
      first_place(run, {&place_window_beside_inspector, "An Asset", false});
  const float inspector = ImGui::FindWindowByName(kInspectorWindow)->Pos.x;
  check((beside.GetWidth() == 420.0F) && (beside.GetHeight() == 360.0F) &&
            (beside.Max.x < inspector) && (beside.Max.x > inspector - 40.0F),
        "an asset's editor first opens beside the Inspector");
  const ImRect centred =
      first_place(run, {&place_window_centred, "Settings", false});
  const ImGuiViewport *view = ImGui::GetMainViewport();
  check(
      (centred.GetWidth() == 420.0F) &&
          (std::fabs(centred.GetCenter().x - view->GetWorkCenter().x) <=
           1.0F) &&
          (std::fabs(centred.GetCenter().y - view->GetWorkCenter().y) <= 1.0F),
      "and a settings window in the middle");
  const ImRect placed(16.0F, 40.0F, 316.0F, 240.0F);
  for (const FirstPlace &place :
       {FirstPlace{&place_window_beside_inspector, "A Placed Asset", true},
        FirstPlace{&place_window_centred, "Placed Settings", true}}) {
    const ImRect stands = first_place(run, place);
    check((stands.Min.x == placed.Min.x) && (stands.Min.y == placed.Min.y) &&
              (stands.Max.x == placed.Max.x) && (stands.Max.y == placed.Max.y),
          "a window asked for at a place and a size opens there");
  }
}

} // namespace

int main() {
  std::string afterReset;
  std::string gameInFront;
  Places first{};
  Places left{};
  {
    WindowRun run("");
    if (!run.ui().ready()) {
      return 2;
    }
    first = all_places();
    check_first_launch(first);
    check_window_menu(run);
    check_shown_by_its_variable(run);
    check_reset(run, first);
    afterReset = layout_file();
    check_minimized(run);
    show_panel(EditorPanel::Game);
    run.settle();
    left = all_places();
    gameInFront = layout_file();
  }
  {
    WindowRun run("", true);
    check(same_places(all_places(), first),
          "a first launch into a minimized window has the same places");
  }
  {
    WindowRun run(afterReset);
    check(same_places(all_places(), first),
          "the layout file holds the reset layout");
  }
  check_stored_front(gameInFront, left);
  check_unseen_problems();
  check_rename_brings_the_tree();
  check_first_place();
  check_scaled();
  check_lines_of_a_small_scale();
  check_scaled_group();
  check_layout_of_another_scale();
  return g_tests.finish("editor_panel_windows");
}
