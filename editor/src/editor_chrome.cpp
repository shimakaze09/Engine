// Implements the editor's top bar (editor_chrome.h): the engine's icon, the
// menus, the centred play controls and, on the right, the Log's unseen
// problems, a scene that could not be saved and the open project's name.
// Whether an agent is connected over MCP is the server's business, not the
// chrome's, so the bar does not show it.

#include "editor_chrome.h"

#include "editor_console_capture.h"
#include "editor_document_prompts.h"
#include "editor_facet_combos.h"
#include "editor_facet_controls.h"
#include "editor_facet_tooltip.h"
#include "editor_main_menus.h"
#include "editor_panel_windows.h"
#include "editor_panels_console.h"
#include "editor_play_mode.h"
#include "editor_play_recording_menu.h"
#include "editor_reference_pickers.h"
#include "editor_scene_document.h"
#include "editor_session.h"
#include "editor_shortcuts.h"
#include "editor_symbols.h"
#include "editor_theme.h"
#include "editor_window_frame.h"

#include <algorithm>
#include <cstddef>
#include <cstdint>
#include <cstdio>
#include <cstring>
#include <ctime>

#include "engine/core/cvar.h"
#include "engine/core/engine_stats.h"
#include "engine/core/local_time.h"
#include "engine/renderer/render_device.h"
#include "imgui.h"
#include "imgui_internal.h"

namespace engine::editor {

namespace {

/// The simulation speed presets Unity's and Unreal's play toolbars offer.
constexpr float kTimeScalePresets[] = {0.1F, 0.25F, 0.5F, 1.0F, 2.0F, 4.0F};

/// The top bar's simulation speed: a combo over sim.time_scale, drawn
/// highlighted whenever the game does not run at real time so a slowed
/// session is never mistaken for a slow game. The value is not saved: a
/// new session always starts at 1.
void draw_time_scale_combo() noexcept {
  const float scale = core::cvar_get_float("sim.time_scale", 1.0F);
  char preview[16] = {};
  std::snprintf(preview, sizeof(preview), "%gx", static_cast<double>(scale));
  const bool offRealTime = scale != 1.0F;
  if (offRealTime) {
    ImGui::PushStyleColor(ImGuiCol_FrameBg,
                          ImGui::GetStyleColorVec4(ImGuiCol_FrameBgActive));
  }
  ImGui::SetNextItemWidth(ImGui::CalcTextSize("0.25x").x +
                          (ImGui::GetStyle().FramePadding.x * 2.0F) +
                          ImGui::GetFrameHeight());
  if (begin_combo("##time_scale", preview)) {
    for (const float preset : kTimeScalePresets) {
      char label[16] = {};
      std::snprintf(label, sizeof(label), "%gx", static_cast<double>(preset));
      if (choice_item(label, preset == scale)) {
        static_cast<void>(core::cvar_set_float("sim.time_scale", preset));
      }
    }
    ImGui::EndCombo();
  }
  if (offRealTime) {
    ImGui::PopStyleColor();
  }
  show_item_tooltip("Simulation speed (sim.time_scale)");
}

/// The bar's vertical padding at scale 1: a 44 pixel bar around the
/// font's 17 at UI scale 1, as the design's toolbar is.
constexpr float kBarPadding = 13.0F;
/// The padding of the controls inside the bar: 30 pixel buttons.
constexpr float kControlPadding = 6.5F;

/// Lays the bar's items out left to right, each centred on the bar's
/// middle line whatever its height, so text, buttons and fields line up.
struct BarCursor final {
  float x = 0.0F;
  float top = 0.0F;
  float height = 0.0F;

  /// Puts the cursor where an item `itemHeight` tall starts.
  void place(float itemHeight) const noexcept {
    ImGui::SetCursorScreenPos(ImVec2(x, top + ((height - itemHeight) * 0.5F)));
  }
  /// Puts the cursor where a line of text starts. ImGui lowers text by the
  /// line's text offset, which the menu bar sets to its own padding, so
  /// that offset is taken back here.
  void place_text() const noexcept {
    const float offset = ImGui::GetCurrentWindow()->DC.CurrLineTextBaseOffset;
    ImGui::SetCursorScreenPos(ImVec2(
        x, top + ((height - ImGui::GetFontSize()) * 0.5F) - offset));
  }
  /// Moves past an item `width` wide and the gap after it.
  void advance(float width, float gap) noexcept { x += width + gap; }
};

/// Draws the engine's icon at the bar's start, as Unreal's title bar does,
/// and leaves the cursor after it.
void draw_bar_icon(float barHeight) noexcept {
  const float side = editor_px(24.0F);
  const ImVec2 at = ImGui::GetCursorScreenPos();
  draw_app_icon(ImGui::GetWindowDrawList(),
                ImVec2(at.x + editor_px(2.0F),
                       ImGui::GetWindowPos().y + ((barHeight - side) * 0.5F)),
                side);
  ImGui::Dummy(ImVec2(side + editor_px(10.0F), 0.0F));
}

/// One-shot automation hook: the editor.autoplay cvar enters play mode on
/// the first eligible frame (scripted verification runs seed it with
/// ENGINE_CVAR_editor_autoplay=1; interactive sessions never set it). The
/// latch lives on the session so a later editor session in the same
/// process re-arms.
void run_autoplay_once() noexcept {
  EditorSession &session = editor_session();
  const bool canPlay = (session.world != nullptr) &&
                       !session.worldRestoreFailed &&
                       (session.playState == PlayState::Stopped);
  if (session.autoplayConsumed || !canPlay) {
    return;
  }
  session.autoplayConsumed = true;
  if (core::cvar_get_bool("editor.autoplay", false)) {
    start_play_mode();
  }
}

/// A symbol button that runs `action`: enabled as the action is, its
/// tooltip `purpose` with the action's chord, and clicking it runs the
/// action, so the bar, the shortcut and the menu never disagree.
void action_button(SymbolButton button, EditorAction action,
                   const char *purpose) noexcept {
  char tooltip[160] = {};
  button.tooltip = action_tooltip(tooltip, sizeof(tooltip), purpose, action);
  button.enabled = editor_action_enabled(action);
  if (symbol_button(button)) {
    static_cast<void>(run_editor_action(action));
  }
}

/// Play, Pause and Step in their capsule. Play is one toggle that shows
/// Stop while a session runs; Pause is on while it holds; Step works while
/// playing too, pausing first.
void draw_play_controls(BarCursor &cursor, float side, float spacing) noexcept {
  const PlayState state = editor_session().playState;
  cursor.place(side);
  begin_capsule();
  SymbolButton play{};
  play.id = "##play_stop";
  play.symbol = (state == PlayState::Stopped) ? Symbol::Play : Symbol::Stop;
  play.on = state != PlayState::Stopped;
  play.primary = true;
  action_button(play, EditorAction::PlayStop,
                (state == PlayState::Stopped)
                    ? "Play"
                    : "Stop; changes made while playing are reverted");
  cursor.advance(side, spacing);
  cursor.place(side);
  SymbolButton pause{};
  pause.id = "##pause";
  pause.symbol = Symbol::Pause;
  pause.on = state == PlayState::Paused;
  action_button(pause, EditorAction::Pause,
                (state == PlayState::Paused) ? "Resume" : "Pause");
  cursor.advance(side, spacing);
  cursor.place(side);
  SymbolButton step{};
  step.id = "##step";
  step.symbol = Symbol::Step;
  action_button(step, EditorAction::Step,
                "Advance one fixed step, pausing first");
  end_capsule();
}

/// The play controls in their capsule, then the simulation speed and the
/// recording status, centred in the bar but never over the menus. Returns
/// where they end.
float draw_transport(float menusEnd, float barHeight) noexcept {
  run_autoplay_once();
  const ImGuiStyle &style = ImGui::GetStyle();
  const float side = ImGui::GetFontSize() + (editor_px(kControlPadding) * 2.0F);
  const float spacing = editor_px(2.0F);
  const float comboWidth = ImGui::CalcTextSize("0.25x").x +
                           (style.FramePadding.x * 2.0F) + side;
  const float groupWidth = (side * 3.0F) + (spacing * 2.0F) +
                           editor_px(6.0F) + editor_px(8.0F) + comboWidth;
  const ImVec2 barPos = ImGui::GetWindowPos();
  const float barWidth = ImGui::GetWindowWidth();
  const float x = std::max(barPos.x + ((barWidth - groupWidth) * 0.5F),
                           menusEnd + editor_px(16.0F));
  BarCursor cursor{x, barPos.y, barHeight};

  ImGui::PushStyleVar(ImGuiStyleVar_FramePadding,
                      ImVec2(style.FramePadding.x, editor_px(kControlPadding)));
  cursor.advance(editor_px(3.0F), 0.0F);
  draw_play_controls(cursor, side, spacing);
  cursor.advance(side, editor_px(14.0F));
  cursor.place(side);
  draw_time_scale_combo();
  ImGui::PopStyleVar();
  cursor.advance(comboWidth, editor_px(10.0F));
  // Placed only before a cue: a cursor moved with no item after it is an
  // ImGui error.
  float end = x + groupWidth;
  if (recording_status_shown()) {
    cursor.place_text();
    draw_recording_status();
    end = std::max(end, ImGui::GetItemRectMax().x);
  }
  caption_control(x, barPos.y, x + groupWidth, barPos.y + barHeight);
  return end;
}

/// Copies `text` into `out`, cut with "..." so it fits `width` pixels in
/// the current font. The display only: what it was cut from is kept whole
/// where it came from.
void fit_text(const char *text, float width, char *out,
              std::size_t capacity) noexcept {
  std::snprintf(out, capacity, "%s", text);
  if (ImGui::CalcTextSize(out).x <= width) {
    return;
  }
  // The longest prefix that fits with the ellipsis, found by halving.
  std::size_t lo = 0U;
  std::size_t hi = std::strlen(out);
  while (lo < hi) {
    const std::size_t mid = (lo + hi + 1U) / 2U;
    char trial[kConsoleMessageCapacity + 4U] = {};
    std::snprintf(trial, sizeof(trial), "%.*s...", static_cast<int>(mid), text);
    if (ImGui::CalcTextSize(trial).x <= width) {
      lo = mid;
    } else {
      hi = mid - 1U;
    }
  }
  std::snprintf(out, capacity, "%.*s...", static_cast<int>(lo), text);
}

/// The room inside the project chip on each side of its name.
float chip_inset() noexcept { return editor_px(8.0F); }

/// The project chip: the open project's `name`, as Unreal's title bar shows
/// it at its right. The scene's name and unsaved mark head the Entities
/// panel, as Unity's Hierarchy shows them.
void draw_project_chip(BarCursor &cursor, float side,
                       const char *name) noexcept {
  const float inner = chip_inset();
  cursor.place(side);
  begin_capsule();
  ImGui::Dummy(ImVec2(inner, side));
  cursor.advance(inner, 0.0F);
  cursor.place_text();
  ImGui::TextUnformatted(name);
  cursor.advance(ImGui::CalcTextSize(name).x, inner);
  // The trailing margin, so the capsule's edge clears the name.
  cursor.place(side);
  ImGui::Dummy(ImVec2(0.0F, side));
  end_capsule();
}

/// What the bar says of a scene whose last save was refused or failed.
constexpr const char *kNotSaved = "Not saved";

/// The right-hand group's items, measured before they are drawn, since the
/// group is laid out from the bar's right edge. A width of zero leaves its
/// item out.
struct StatusGroup final {
  float console = 0.0F;
  float notSaved = 0.0F;
  float chip = 0.0F;
  /// The project's name as the chip shows it, cut to the room it has.
  char project[sizeof(EditorSession::projectName) + 4U] = {};

  float width(float gap) const noexcept {
    return ((console > 0.0F) ? (console + gap) : 0.0F) +
           ((notSaved > 0.0F) ? (notSaved + gap) : 0.0F) + chip;
  }
};

/// Measures the group's items for `room` pixels. The project's name gives
/// way first: it is cut, and left out where hardly any of it would show.
StatusGroup measure_status_group(float room, float gap) noexcept {
  StatusGroup group{};
  group.console = console_status_indicator_width();
  group.notSaved = (scene_document_last_error()[0] != '\0')
                       ? ImGui::CalcTextSize(kNotSaved).x
                       : 0.0F;
  const char *name = editor_session().projectName;
  const float nameRoom = room - group.width(gap) - (chip_inset() * 2.0F);
  if ((name[0] != '\0') && (nameRoom >= editor_px(24.0F))) {
    fit_text(name, nameRoom, group.project, sizeof(group.project));
    group.chip = ImGui::CalcTextSize(group.project).x + (chip_inset() * 2.0F);
  }
  return group;
}

/// The right-hand group, laid out against the bar's right edge and clear of
/// `transportEnd`: unseen Log warnings and errors, a scene that could not be
/// saved, with the reason in its tooltip (File > Save As opens no prompt, so
/// this is where it is seen), and the project chip.
void draw_status_group(float transportEnd, float barHeight) noexcept {
  const ImGuiStyle &style = ImGui::GetStyle();
  ImGui::PushStyleVar(ImGuiStyleVar_FramePadding,
                      ImVec2(style.FramePadding.x, editor_px(kControlPadding)));
  const float gap = editor_px(10.0F);
  const ImVec2 barPos = ImGui::GetWindowPos();
  const float right =
      barPos.x + ImGui::GetWindowWidth() - window_controls_width() - gap;
  const StatusGroup group =
      measure_status_group(right - transportEnd - gap, gap);
  BarCursor cursor{right - group.width(gap), barPos.y, barHeight};
  // The project chip is a label, so the bar moves the window from it too;
  // the others take the mouse.
  if (group.console > 0.0F) {
    caption_control(cursor.x, barPos.y, cursor.x + group.console,
                    barPos.y + barHeight);
    cursor.place_text();
    draw_console_status_indicator();
    cursor.advance(group.console, gap);
  }
  if (group.notSaved > 0.0F) {
    caption_control(cursor.x, barPos.y, cursor.x + group.notSaved,
                    barPos.y + barHeight);
    cursor.place_text();
    ImGui::TextColored(theme_tone_color(ThemeTone::Danger), "%s", kNotSaved);
    show_item_tooltip("%s", scene_document_last_error());
    cursor.advance(group.notSaved, gap);
  }
  if (group.chip > 0.0F) {
    draw_project_chip(cursor, ImGui::GetFrameHeight(), group.project);
  }
  ImGui::PopStyleVar();
}

/// The Log's most recent warning or worse, cached until the Log changes.
struct LastProblem final {
  std::uint64_t ingested = UINT64_MAX;
  std::size_t count = SIZE_MAX;
  bool found = false;
  core::LogLevel level = core::LogLevel::Warning;
  char message[kConsoleMessageCapacity] = {};
};
LastProblem g_lastProblem{};
/// The entry being read; static, as an entry is larger than a stack frame
/// wants and the status bar is drawn on the main thread only.
ConsoleEntry g_scratchEntry{};

/// The entries read back from the newest when looking for a problem: a
/// burst of Info lines longer than this hides an older warning, which the
/// Log still shows.
constexpr std::size_t kProblemScan = 256U;

const LastProblem &last_problem() noexcept {
  const std::uint64_t ingested = console_capture_total_ingested();
  const std::size_t count = console_capture_entry_count();
  if ((ingested == g_lastProblem.ingested) && (count == g_lastProblem.count)) {
    return g_lastProblem;
  }
  g_lastProblem.ingested = ingested;
  g_lastProblem.count = count;
  g_lastProblem.found = false;
  for (std::size_t back = 0U; (back < count) && (back < kProblemScan);
       ++back) {
    if (!console_capture_get_entry(count - 1U - back, &g_scratchEntry)) {
      break;
    }
    const core::LogLevel level = g_scratchEntry.level;
    if ((level == core::LogLevel::Warning) || (level == core::LogLevel::Error) ||
        (level == core::LogLevel::Fatal)) {
      g_lastProblem.found = true;
      g_lastProblem.level = level;
      std::memcpy(g_lastProblem.message, g_scratchEntry.message,
                  sizeof(g_lastProblem.message));
      g_lastProblem.message[sizeof(g_lastProblem.message) - 1U] = '\0';
      break;
    }
  }
  return g_lastProblem;
}

/// The canvas tinted toward the accent: the bar's colour while a session
/// runs, the cue that edits made now are reverted on Stop.
ImVec4 running_tint() noexcept {
  const ImVec4 canvas = theme_color_vec4(current_theme_tokens().canvas);
  const ImVec4 accent = theme_color_vec4(current_accent_colors().base);
  constexpr float kTint = 0.28F;
  return ImVec4(canvas.x + ((accent.x - canvas.x) * kTint),
                canvas.y + ((accent.y - canvas.y) * kTint),
                canvas.z + ((accent.z - canvas.z) * kTint), 1.0F);
}

/// The graphics API the render device draws with, as the status bar names
/// it: "Vulkan" for "bgfx/Vulkan", the device's own name otherwise, and
/// nothing before the device is up.
const char *graphics_api_name() noexcept {
  const renderer::RenderDevice *device = renderer::render_device();
  if (device == nullptr) {
    return "";
  }
  const char *slash = std::strchr(device->name, '/');
  return (slash != nullptr) ? slash + 1 : device->name;
}

/// "    Saved 12:05" on the computer's clock once this session has saved
/// the scene, as Google Docs and Figma say when work last reached disk;
/// "" before then.
void saved_label(char *out, std::size_t size) noexcept {
  const std::time_t savedAt = scene_document_saved_at();
  if (savedAt == 0) {
    out[0] = '\0';
    return;
  }
  const std::tm local = core::local_time(savedAt);
  std::snprintf(out, size, "    Saved %02d:%02d", local.tm_hour,
                local.tm_min);
}

/// The status bar's right group, the play state with the simulation speed,
/// the graphics API, the frame rate and when the scene was last saved,
/// against the bar's right edge. Returns its width.
float draw_status_right(float height, float pad) noexcept {
  const PlayState state = editor_session().playState;
  const char *stateName = (state == PlayState::Playing)  ? "Playing"
                          : (state == PlayState::Paused) ? "Paused"
                                                         : "Edit";
  char saved[32] = {};
  saved_label(saved, sizeof(saved));
  char right[128] = {};
  std::snprintf(right, sizeof(right), "%s  %gx    %s    %.0f fps%s",
                stateName,
                static_cast<double>(core::cvar_get_float("sim.time_scale", 1.0F)),
                graphics_api_name(),
                static_cast<double>(core::get_engine_stats().fps), saved);
  const float width = ImGui::CalcTextSize(right).x;
  ImGui::SetCursorPos(ImVec2(ImGui::GetWindowWidth() - pad - width,
                             (height - ImGui::GetFontSize()) * 0.5F));
  ImGui::TextColored(theme_tone_color(ThemeTone::Secondary), "%s", right);
  return width;
}

/// The imports the editor runs by itself, ending at `right`: the one running
/// and how many follow it, or how many wait while the scene plays. Returns
/// the width it took, 0 when there is nothing to import, and while it cannot
/// be told yet whether anything that was imported before changed.
float draw_import_progress(float height, float right) noexcept {
  const AssetImportStatus status = editor_session().imports.status();
  if ((status.left == 0U) || status.noPacker || status.brief) {
    return 0.0F;
  }
  char text[160] = {};
  if (status.running[0] != '\0') {
    char name[96] = {};
    fit_text(path_leaf(status.running), editor_px(220.0F), name, sizeof(name));
    const char *doing = status.updating ? "Updating" : "Importing";
    if (status.left == 1U) {
      std::snprintf(text, sizeof(text), "%s %s", doing, name);
    } else {
      std::snprintf(text, sizeof(text), "%s %s and %zu more", doing, name,
                    status.left - 1U);
    }
  } else if (editor_session().playState != PlayState::Stopped) {
    std::snprintf(text, sizeof(text), "%zu to %s after Stop", status.left,
                  status.updating ? "update" : "import");
  } else {
    return 0.0F;
  }
  const float width = ImGui::CalcTextSize(text).x;
  ImGui::SetCursorPos(
      ImVec2(right - width, (height - ImGui::GetFontSize()) * 0.5F));
  ImGui::TextColored(theme_tone_color(ThemeTone::Secondary), "%s", text);
  return width;
}

/// The Log's latest warning or error at the bar's left, its first line cut
/// to `room`; clicking it opens and focuses the Log, which has all of it.
void draw_last_problem(float height, float pad, float room) noexcept {
  const LastProblem &problem = last_problem();
  const float glyph = editor_px(14.0F);
  const float gap = editor_px(6.0F);
  if (!problem.found || (room <= glyph + gap)) {
    return;
  }
  char line[kConsoleMessageCapacity] = {};
  std::snprintf(line, sizeof(line), "%.*s",
                static_cast<int>(std::strcspn(problem.message, "\r\n")),
                problem.message);
  char shown[kConsoleMessageCapacity + 4U] = {};
  fit_text(line, room - glyph - gap, shown, sizeof(shown));
  const float shownWidth = glyph + gap + ImGui::CalcTextSize(shown).x;
  ImGui::SetCursorPos(ImVec2(pad, 0.0F));
  const ImVec2 at = ImGui::GetCursorScreenPos();
  if (ImGui::InvisibleButton("##last_problem", ImVec2(shownWidth, height))) {
    show_panel(EditorPanel::Log);
    editor_session().console.focusRequested = true;
  }
  show_item_tooltip("%s\nClick to open the Log", problem.message);
  const bool error = problem.level != core::LogLevel::Warning;
  const ThemeTone tone = error ? ThemeTone::Danger : ThemeTone::Warning;
  draw_symbol(ImGui::GetWindowDrawList(), error ? Symbol::Error : Symbol::Warn,
              ImVec2(at.x, at.y + ((height - glyph) * 0.5F)), glyph,
              ImGui::GetColorU32(theme_tone_color(tone)));
  ImGui::SetCursorPos(
      ImVec2(pad + glyph + gap, (height - ImGui::GetFontSize()) * 0.5F));
  ImGui::TextColored(theme_tone_color(tone), "%s", shown);
}

} // namespace

void draw_top_bar() noexcept {
  sync_window_frame();
  const bool running = editor_session().playState != PlayState::Stopped;
  if (running) {
    ImGui::PushStyleColor(ImGuiCol_MenuBarBg, running_tint());
  }
  const ImGuiStyle &style = ImGui::GetStyle();
  ImGui::PushStyleVar(ImGuiStyleVar_FramePadding,
                      ImVec2(style.FramePadding.x, editor_px(kBarPadding)));
  // The bar lies on the canvas, so an edge would draw a line around it.
  ImGui::PushStyleVar(ImGuiStyleVar_WindowBorderSize, 0.0F);
  const bool open = ImGui::BeginMainMenuBar();
  ImGui::PopStyleVar(2);
  if (running) {
    ImGui::PopStyleColor();
  }
  if (!open) {
    draw_document_prompts();
    return;
  }
  const float barHeight = ImGui::GetWindowHeight();
  begin_caption();
  draw_bar_icon(barHeight);
  const float menusStart = ImGui::GetCursorScreenPos().x;
  draw_main_menus();
  const float menusEnd = ImGui::GetItemRectMax().x;
  const float barTop = ImGui::GetWindowPos().y;
  caption_control(menusStart, barTop, menusEnd, barTop + barHeight);
  const float transportEnd = draw_transport(menusEnd, barHeight);
  draw_status_group(transportEnd, barHeight);
  end_caption_with_controls();
  ImGui::EndMainMenuBar();
  draw_document_prompts();
}

void draw_status_bar() noexcept {
  ImGuiViewport *viewport = ImGui::GetMainViewport();
  if (viewport == nullptr) {
    return;
  }
  const float height = editor_px(26.0F);
  const float pad = editor_px(12.0F);
  ImGui::PushStyleColor(ImGuiCol_WindowBg,
                        theme_color_vec4(current_theme_tokens().canvas));
  ImGui::PushStyleVar(ImGuiStyleVar_WindowPadding, ImVec2(pad, 0.0F));
  ImGui::PushStyleVar(ImGuiStyleVar_WindowBorderSize, 0.0F);
  ImGui::PushStyleVar(ImGuiStyleVar_WindowRounding, 0.0F);
  constexpr ImGuiWindowFlags kFlags =
      ImGuiWindowFlags_NoScrollbar | ImGuiWindowFlags_NoScrollWithMouse |
      ImGuiWindowFlags_NoSavedSettings;
  const bool open = ImGui::BeginViewportSideBar("##StatusBar", viewport,
                                                ImGuiDir_Down, height, kFlags);
  ImGui::PopStyleVar(3);
  ImGui::PopStyleColor();
  if (open) {
    const float gap = editor_px(24.0F);
    const float statusLeft =
        ImGui::GetWindowWidth() - pad - draw_status_right(height, pad);
    const float importWidth = draw_import_progress(height, statusLeft - gap);
    const float shownLeft =
        (importWidth > 0.0F) ? (statusLeft - gap - importWidth) : statusLeft;
    draw_last_problem(height, pad, shownLeft - gap - pad);
  }
  ImGui::End();
}

} // namespace engine::editor
