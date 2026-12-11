// Implements the editor's top bar (editor_chrome.h): the Facet mark, the
// menus, the centred play controls and the document, agent and
// Preferences group on the right.

#include "editor_chrome.h"

#include "editor_console_capture.h"
#include "editor_facet_controls.h"
#include "editor_panels_console.h"
#include "editor_panels_main.h"
#include "editor_play_mode.h"
#include "editor_play_recording_menu.h"
#include "editor_scene_document.h"
#include "editor_session.h"
#include "editor_shortcuts.h"
#include "editor_symbols.h"
#include "editor_theme.h"

#include <algorithm>
#include <cstdint>
#include <cstdio>
#include <cstring>

#include "engine/core/cvar.h"
#include "engine/core/engine_stats.h"
#include "engine/core/mcp_server.h"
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
  if (ImGui::BeginCombo("##time_scale", preview)) {
    for (const float preset : kTimeScalePresets) {
      char label[16] = {};
      std::snprintf(label, sizeof(label), "%gx", static_cast<double>(preset));
      if (ImGui::Selectable(label, preset == scale)) {
        static_cast<void>(core::cvar_set_float("sim.time_scale", preset));
      }
    }
    ImGui::EndCombo();
  }
  if (offRealTime) {
    ImGui::PopStyleColor();
  }
  ImGui::SetItemTooltip("Simulation speed (sim.time_scale)");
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

/// Draws the Facet mark, an accent square with two facets, and leaves the
/// cursor after it.
void draw_mark(float barHeight) noexcept {
  const float side = editor_px(20.0F);
  const ImVec2 at = ImGui::GetCursorScreenPos();
  const ImVec2 min(at.x + editor_px(4.0F),
                   ImGui::GetWindowPos().y + ((barHeight - side) * 0.5F));
  ImDrawList *list = ImGui::GetWindowDrawList();
  const AccentColors a = current_accent_colors();
  const ImVec2 max(min.x + side, min.y + side);
  list->AddRectFilled(min, max, theme_color_u32(a.base), side * 0.3F);
  const auto p = [&](float u, float v) noexcept {
    return ImVec2(min.x + (u * side), min.y + (v * side));
  };
  list->AddTriangleFilled(p(0.225F, 0.225F), p(0.635F, 0.225F),
                          p(0.225F, 0.635F), IM_COL32(255, 255, 255, 97));
  list->AddTriangleFilled(p(0.775F, 0.775F), p(0.44F, 0.775F),
                          p(0.775F, 0.44F), IM_COL32(255, 255, 255, 230));
  ImGui::Dummy(ImVec2(side + editor_px(12.0F), 0.0F));
}

/// The play controls in their capsule, then the simulation speed and the
/// recording status, centred in the bar but never over the menus.
void draw_transport(float menusEnd, float barHeight) noexcept {
  const bool hasWorld = editor_session().world != nullptr;
  const bool canPlay = hasWorld && !editor_session().worldRestoreFailed &&
                       (editor_session().playState != PlayState::Playing);
  // One-shot automation hook: the editor.autoplay cvar enters play mode on
  // the first eligible frame (scripted verification runs seed it with
  // ENGINE_CVAR_editor_autoplay=1; interactive sessions never set it). The
  // latch lives on the session so a later editor session in the same
  // process re-arms.
  if (!editor_session().autoplayConsumed && canPlay &&
      (editor_session().playState == PlayState::Stopped)) {
    editor_session().autoplayConsumed = true;
    if (core::cvar_get_bool("editor.autoplay", false)) {
      start_play_mode();
    }
  }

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

  // The play controls run the same actions as their shortcuts and the
  // Edit menu, so the three can never disagree. Play is one toggle that
  // shows Stop while a session runs; Pause is on while it holds; Step works
  // while playing too, pausing first.
  const PlayState state = editor_session().playState;
  const auto tip = [](char *out, std::size_t size, const char *purpose,
                      EditorAction action) noexcept {
    const char *chord = editor_shortcut_text(action);
    if (chord[0] != '\0') {
      std::snprintf(out, size, "%s (%s)", purpose, chord);
    } else {
      std::snprintf(out, size, "%s", purpose);
    }
    return out;
  };
  char tooltip[160] = {};
  ImGui::PushStyleVar(ImGuiStyleVar_FramePadding,
                      ImVec2(style.FramePadding.x, editor_px(kControlPadding)));
  cursor.advance(editor_px(3.0F), 0.0F);
  cursor.place(side);
  begin_capsule();
  SymbolButton play{};
  play.id = "##play_stop";
  play.symbol = (state == PlayState::Stopped) ? Symbol::Play : Symbol::Stop;
  play.on = state != PlayState::Stopped;
  play.primary = true;
  play.enabled = editor_action_enabled(EditorAction::PlayStop);
  play.tooltip =
      tip(tooltip, sizeof(tooltip),
          (state == PlayState::Stopped)
              ? "Play"
              : "Stop; changes made while playing are reverted",
          EditorAction::PlayStop);
  if (symbol_button(play)) {
    static_cast<void>(run_editor_action(EditorAction::PlayStop));
  }
  cursor.advance(side, spacing);
  cursor.place(side);
  SymbolButton pause{};
  pause.id = "##pause";
  pause.symbol = Symbol::Pause;
  pause.on = state == PlayState::Paused;
  pause.enabled = editor_action_enabled(EditorAction::Pause);
  pause.tooltip = tip(tooltip, sizeof(tooltip),
                      (state == PlayState::Paused) ? "Resume" : "Pause",
                      EditorAction::Pause);
  if (symbol_button(pause)) {
    static_cast<void>(run_editor_action(EditorAction::Pause));
  }
  cursor.advance(side, spacing);
  cursor.place(side);
  SymbolButton step{};
  step.id = "##step";
  step.symbol = Symbol::Step;
  step.enabled = editor_action_enabled(EditorAction::Step);
  step.tooltip = tip(tooltip, sizeof(tooltip),
                     "Advance one fixed step, pausing first", EditorAction::Step);
  if (symbol_button(step)) {
    static_cast<void>(run_editor_action(EditorAction::Step));
  }
  end_capsule();
  cursor.advance(side, editor_px(14.0F));
  cursor.place(side);
  draw_time_scale_combo();
  ImGui::PopStyleVar();
  cursor.advance(comboWidth, editor_px(10.0F));
  cursor.place_text();
  draw_recording_status();
}

/// The right-hand group, laid out against the bar's right edge: unseen
/// Log warnings and errors, a failed save's refusal (File > Save As opens
/// no prompt, so this is where it is seen), the document chip, the agent
/// link while an agent can connect, and Preferences.
void draw_document_group(float barHeight) noexcept {
  const ImGuiStyle &style = ImGui::GetStyle();
  ImGui::PushStyleVar(ImGuiStyleVar_FramePadding,
                      ImVec2(style.FramePadding.x, editor_px(kControlPadding)));
  const float side = ImGui::GetFrameHeight();
  const float gap = editor_px(10.0F);
  const float inner = editor_px(8.0F);
  const float dot = editor_px(7.0F);
  const bool dirty = scene_document_is_dirty();
  const char *name = scene_document_display_name();
  const char *saveError = scene_document_last_error();
  const std::uint16_t port = core::mcp_socket_port();
  const bool agent = (port != 0U) || core::mcp_stdio_active();

  const float consoleWidth = console_status_indicator_width();
  const float errorWidth =
      (saveError[0] != '\0') ? ImGui::CalcTextSize(saveError).x : 0.0F;
  const float nameWidth = ImGui::CalcTextSize(name).x;
  const float editedWidth = ImGui::CalcTextSize("Edited").x;
  const float chipWidth =
      inner + nameWidth + (dirty ? (inner + editedWidth + inner + side) : inner);
  const float agentWidth =
      agent ? (dot + editor_px(6.0F) + ImGui::CalcTextSize("Agent").x + gap)
            : 0.0F;
  float width = chipWidth + gap + agentWidth + side;
  width += (consoleWidth > 0.0F) ? (consoleWidth + gap) : 0.0F;
  width += (errorWidth > 0.0F) ? (errorWidth + gap) : 0.0F;
  const ImVec2 barPos = ImGui::GetWindowPos();
  const float right = barPos.x + ImGui::GetWindowWidth() - editor_px(10.0F);
  BarCursor cursor{right - width, barPos.y, barHeight};

  if (consoleWidth > 0.0F) {
    cursor.place_text();
    draw_console_status_indicator();
    cursor.advance(consoleWidth, gap);
  }
  if (saveError[0] != '\0') {
    cursor.place_text();
    ImGui::TextColored(theme_tone_color(ThemeTone::Danger), "%s", saveError);
    cursor.advance(errorWidth, gap);
  }

  // The document chip: the scene's name, and while it has unsaved changes
  // "Edited" and its Save button, so a saved scene shows no Save at all.
  // The button is the chip's height, so the capsule hugs it.
  cursor.place(side);
  begin_capsule();
  ImGui::Dummy(ImVec2(inner, side));
  cursor.advance(inner, 0.0F);
  cursor.place_text();
  ImGui::TextUnformatted(name);
  cursor.advance(nameWidth, inner);
  if (dirty) {
    cursor.place_text();
    ImGui::TextDisabled("Edited");
    cursor.advance(editedWidth, inner);
    cursor.place(side);
    SymbolButton save{};
    save.id = "##save_scene";
    save.symbol = Symbol::Save;
    save.on = true;
    save.enabled = editor_action_enabled(EditorAction::SaveScene);
    char tooltip[96] = {};
    const char *chord = editor_shortcut_text(EditorAction::SaveScene);
    if (chord[0] != '\0') {
      std::snprintf(tooltip, sizeof(tooltip), "Save (%s)", chord);
    } else {
      std::snprintf(tooltip, sizeof(tooltip), "Save");
    }
    save.tooltip = tooltip;
    if (symbol_button(save)) {
      static_cast<void>(run_editor_action(EditorAction::SaveScene));
    }
    cursor.advance(side, gap);
  } else {
    // The trailing margin, so the capsule's edge clears the name.
    cursor.place(side);
    ImGui::Dummy(ImVec2(0.0F, side));
    cursor.advance(0.0F, gap);
  }
  end_capsule();

  if (agent) {
    const float centre = barPos.y + (barHeight * 0.5F);
    ImGui::GetWindowDrawList()->AddCircleFilled(
        ImVec2(cursor.x + (dot * 0.5F), centre), dot * 0.5F,
        theme_color_u32(current_theme_tokens().success));
    cursor.advance(dot, editor_px(6.0F));
    cursor.place_text();
    ImGui::TextUnformatted("Agent");
    if (port != 0U) {
      ImGui::SetItemTooltip("An agent can drive this editor over MCP on port %u",
                            static_cast<unsigned>(port));
    } else {
      ImGui::SetItemTooltip("An agent drives this editor over MCP on its "
                            "standard input");
    }
    cursor.advance(ImGui::CalcTextSize("Agent").x, gap);
  }

  cursor.place(side);
  SymbolButton preferences{};
  preferences.id = "##preferences";
  preferences.symbol = Symbol::Gear;
  preferences.on = core::cvar_get_bool("editor.show_preferences", false);
  preferences.tooltip = "Preferences";
  if (symbol_button(preferences)) {
    static_cast<void>(core::cvar_set_bool("editor.show_preferences",
                                          !preferences.on));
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

/// Copies `text` into `out`, cut with "..." so it fits `width` pixels in
/// the current font. The display only: the Log keeps the whole message.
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

} // namespace

void draw_top_bar() noexcept {
  const bool running = editor_session().playState != PlayState::Stopped;
  if (running) {
    ImGui::PushStyleColor(ImGuiCol_MenuBarBg, running_tint());
  }
  const ImGuiStyle &style = ImGui::GetStyle();
  ImGui::PushStyleVar(ImGuiStyleVar_FramePadding,
                      ImVec2(style.FramePadding.x, editor_px(kBarPadding)));
  const bool open = ImGui::BeginMainMenuBar();
  ImGui::PopStyleVar();
  if (running) {
    ImGui::PopStyleColor();
  }
  if (!open) {
    draw_document_prompts();
    return;
  }
  const float barHeight = ImGui::GetWindowHeight();
  draw_mark(barHeight);
  draw_main_menus();
  const float menusEnd = ImGui::GetItemRectMax().x;
  draw_transport(menusEnd, barHeight);
  draw_document_group(barHeight);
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
  if (!open) {
    ImGui::End();
    return;
  }
  const float textY = (height - ImGui::GetFontSize()) * 0.5F;
  const float width = ImGui::GetWindowWidth();

  // The right group: the play state with the simulation speed, then the
  // frame rate.
  const PlayState state = editor_session().playState;
  const char *stateName = (state == PlayState::Playing)  ? "Playing"
                          : (state == PlayState::Paused) ? "Paused"
                                                         : "Edit";
  char right[64] = {};
  std::snprintf(right, sizeof(right), "%s  %gx    %.0f fps", stateName,
                static_cast<double>(core::cvar_get_float("sim.time_scale", 1.0F)),
                static_cast<double>(core::get_engine_stats().fps));
  const float rightWidth = ImGui::CalcTextSize(right).x;
  ImGui::SetCursorPos(ImVec2(width - pad - rightWidth, textY));
  ImGui::TextColored(theme_tone_color(ThemeTone::Secondary), "%s", right);

  // The Log's latest warning or error, cut to the room left of the group.
  const LastProblem &problem = last_problem();
  const float glyph = editor_px(14.0F);
  const float gap = editor_px(6.0F);
  const float room = width - (pad * 2.0F) - rightWidth - editor_px(24.0F);
  if (problem.found && (room > glyph + gap)) {
    char shown[kConsoleMessageCapacity + 4U] = {};
    fit_text(problem.message, room - glyph - gap, shown, sizeof(shown));
    const float shownWidth = glyph + gap + ImGui::CalcTextSize(shown).x;
    ImGui::SetCursorPos(ImVec2(pad, 0.0F));
    const ImVec2 at = ImGui::GetCursorScreenPos();
    if (ImGui::InvisibleButton("##last_problem", ImVec2(shownWidth, height))) {
      static_cast<void>(core::cvar_set_bool("editor.show_log", true));
      editor_session().console.focusRequested = true;
    }
    ImGui::SetItemTooltip("%s\nClick to open the Log", problem.message);
    const bool error = problem.level != core::LogLevel::Warning;
    const ThemeTone tone = error ? ThemeTone::Danger : ThemeTone::Warning;
    draw_symbol(ImGui::GetWindowDrawList(),
                error ? Symbol::Error : Symbol::Warn,
                ImVec2(at.x, at.y + ((height - glyph) * 0.5F)), glyph,
                ImGui::GetColorU32(theme_tone_color(tone)));
    ImGui::SetCursorPos(ImVec2(pad + glyph + gap, textY));
    ImGui::TextColored(theme_tone_color(tone), "%s", shown);
  }
  ImGui::End();
}

} // namespace engine::editor
