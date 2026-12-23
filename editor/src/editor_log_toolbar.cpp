// Implements the Log's toolbar (editor_log_toolbar.h).

#include "editor_log_toolbar.h"

#include "editor_console_capture.h"
#include "editor_facet_controls.h"
#include "editor_facet_menus.h"
#include "editor_facet_tooltip.h"
#include "editor_session.h"

#include "imgui.h"

#include "engine/core/logging.h"

#include <algorithm>
#include <cstddef>
#include <cstdint>
#include <cstdio>

namespace engine::editor {

namespace {

/// What the toolbar shows, from the most a panel has room for to the least.
enum class LogToolbarForm : std::uint8_t {
  Words,   ///< Every level by its word and its count.
  Symbols, ///< Every level by its symbol and its count.
  Few,     ///< Symbols alone; the view toggles are behind the filter button.
};

/// How the toolbar is laid out in its panel.
struct LogToolbarFit final {
  LogToolbarForm form = LogToolbarForm::Words;
  /// The filters and toggles have a second row.
  bool wraps = false;
};

/// One segment of the level filter: the level it shows or hides, or the
/// two, and how many lines they hold.
struct LogLevelSegment final {
  const char *label = "";
  Symbol symbol = Symbol::Info;
  bool *shown = nullptr;
  bool *alsoShown = nullptr;
  std::uint32_t lines = 0U;
};

/// The level filter's segments in `form`, over `filter`, `count` of them.
struct LogLevelSegments final {
  std::array<LogLevelSegment, 4> at{};
  std::size_t count = 0U;
};

LogLevelSegments level_segments(ConsoleFilter &filter,
                                LogToolbarForm form) noexcept {
  const std::uint32_t errors =
      console_capture_level_count(core::LogLevel::Error);
  const std::uint32_t fatals =
      console_capture_level_count(core::LogLevel::Fatal);
  LogLevelSegments segments{};
  segments.at = {{
      {"Info", Symbol::Info, &filter.showInfo, nullptr,
       console_capture_level_count(core::LogLevel::Info)},
      {"Warn", Symbol::Warn, &filter.showWarning, nullptr,
       console_capture_level_count(core::LogLevel::Warning)},
      {"Error", Symbol::Error, &filter.showError, nullptr, errors},
      {"Fatal", Symbol::Error, &filter.showFatal, nullptr, fatals},
  }};
  segments.count = segments.at.size();
  if (form != LogToolbarForm::Words) {
    // A fatal line shows the error's symbol, so one symbol stands for both.
    segments.at[2].alsoShown = &filter.showFatal;
    segments.at[2].lines = errors + fatals;
    segments.count = 3U;
  }
  return segments;
}

/// Room for a segment's count and its ending null.
constexpr std::size_t kCountCapacity = 16U;

/// Writes the count a segment shows: nothing without a line, so an empty
/// log reads clean, and "999+" past that, so a busy log does not keep
/// widening the filter.
void segment_count_text(const LogLevelSegment &segment, LogToolbarForm form,
                        char (&out)[kCountCapacity]) noexcept {
  out[0] = '\0';
  if ((segment.lines == 0U) || (form == LogToolbarForm::Few)) {
    return;
  }
  if (segment.lines > 999U) {
    std::snprintf(out, sizeof(out), "999+");
  } else {
    std::snprintf(out, sizeof(out), "%u", segment.lines);
  }
}

/// The symbol a segment draws in `form`; Symbol::Count for its word.
Symbol segment_symbol(const LogLevelSegment &segment,
                      LogToolbarForm form) noexcept {
  return (form == LogToolbarForm::Words) ? Symbol::Count : segment.symbol;
}

/// The gap between segments and between symbol buttons.
float toolbar_gap() noexcept { return editor_px(2.0F); }

/// How far the level filter's backing reaches past its segments.
float capsule_inset() noexcept { return editor_px(3.0F); }

/// The room the filters and toggles take at the row's end: the level
/// filter, then the filter button, and before it in every form but the
/// least a rule and three view toggles.
float log_tail_width(ConsoleFilter &filter, LogToolbarForm form) noexcept {
  const float gap = toolbar_gap();
  const float button = ImGui::GetFrameHeight() + gap;
  float width =
      (capsule_inset() * 2.0F) - gap + ImGui::GetStyle().ItemSpacing.x + button;
  const LogLevelSegments segments = level_segments(filter, form);
  for (std::size_t i = 0U; i < segments.count; ++i) {
    char count[kCountCapacity] = {};
    segment_count_text(segments.at[i], form, count);
    width += segment_width(segments.at[i].label, count,
                           segment_symbol(segments.at[i], form)) +
             gap;
  }
  if (form != LogToolbarForm::Few) {
    width += toolbar_rule_width() + (button * 3.0F);
  }
  return width;
}

/// The level filter as one segmented control.
void draw_level_filter(ConsoleFilter &filter, LogToolbarForm form) noexcept {
  begin_capsule();
  const LogLevelSegments segments = level_segments(filter, form);
  for (std::size_t i = 0U; i < segments.count; ++i) {
    const LogLevelSegment &segment = segments.at[i];
    if (i > 0U) {
      ImGui::SameLine(0.0F, toolbar_gap());
    }
    char count[kCountCapacity] = {};
    segment_count_text(segment, form, count);
    bool shown = *segment.shown ||
                 ((segment.alsoShown != nullptr) && *segment.alsoShown);
    if (segment_toggle(segment.label, &shown, count,
                       segment_symbol(segment, form))) {
      *segment.shown = shown;
      if (segment.alsoShown != nullptr) {
        *segment.alsoShown = shown;
      }
    }
  }
  end_capsule();
}

/// The view toggles as symbols, after a rule.
void draw_log_view_toggles(ConsolePanelState &console) noexcept {
  toolbar_rule();
  for (const LogViewToggle &toggle : log_view_toggles(console)) {
    SymbolButton button{};
    button.id = toggle.id;
    button.symbol = toggle.symbol;
    button.tooltip = toggle.tooltip;
    button.on = *toggle.on;
    ImGui::SameLine(0.0F, toolbar_gap());
    if (symbol_button(button)) {
      *toggle.on = !*toggle.on;
    }
  }
  ImGui::SameLine(0.0F, toolbar_gap());
}

/// The filter button and the channel and since-Play filters behind it, and
/// the view toggles where the toolbar does not show them; the button reads
/// on while a filter narrows the log.
void draw_log_filters(ConsolePanelState &console,
                      LogToolbarForm form) noexcept {
  ConsoleFilter &filter = console.filter;
  SymbolButton filters{};
  filters.id = "##log_filters";
  filters.symbol = Symbol::Filter;
  filters.tooltip = (form == LogToolbarForm::Few)
                        ? "Filters and view options"
                        : "Show one channel, or only the last Play";
  filters.on = (filter.channelFilter[0] != '\0') || filter.sessionOnly;
  if (symbol_button(filters)) {
    ImGui::OpenPopup("log_filters");
  }
  if (!ImGui::BeginPopup("log_filters")) {
    return;
  }
  ImGui::SetNextItemWidth(editor_px(180.0F));
  ImGui::InputTextWithHint("##ConsoleChannel", "Channel, such as physics",
                           filter.channelFilter, sizeof(filter.channelFilter));
  show_item_tooltip("Shows only the lines of the channel with this name");
  static_cast<void>(check_item("Since Last Play", &filter.sessionOnly));
  show_item_tooltip("Shows only the lines logged since Play last started");
  if (form == LogToolbarForm::Few) {
    ImGui::Separator();
    for (const LogViewToggle &toggle : log_view_toggles(console)) {
      static_cast<void>(check_item(toggle.symbol, toggle.label, toggle.on));
      show_item_tooltip("%s", toggle.tooltip);
    }
  }
  ImGui::EndPopup();
}

/// The height the toolbar takes in two rows, with the gap after it.
float two_row_height() noexcept {
  return (ImGui::GetFrameHeightWithSpacing() * 2.0F) + capsule_inset() +
         ImGui::GetStyle().ItemSpacing.y;
}

/// Fits the toolbar to its panel: one row with words where that leaves the
/// search its room; else, `tall` permitting, the filters go on a second
/// row, `row` pixels wide; else they keep to the first, `rest` pixels of it
/// after Clear. Either takes the fullest form that fits it.
LogToolbarFit fit_log_toolbar(ConsoleFilter &filter, float row, float rest,
                              bool tall) noexcept {
  const float spacing = ImGui::GetStyle().ItemSpacing.x;
  if (log_tail_width(filter, LogToolbarForm::Words) + spacing +
          editor_px(120.0F) <=
      rest) {
    return {};
  }
  const float room = tall ? row : (rest - spacing - editor_px(100.0F));
  for (const LogToolbarForm form :
       {LogToolbarForm::Words, LogToolbarForm::Symbols}) {
    if (log_tail_width(filter, form) <= room) {
      return {form, tall};
    }
  }
  return {LogToolbarForm::Few, tall};
}

} // namespace

std::array<LogViewToggle, 3>
log_view_toggles(ConsolePanelState &console) noexcept {
  return {{{"##log_collapse", Symbol::Collapse, "Collapse",
            "Collapse identical lines", &console.collapseView},
           {"##log_autoscroll", Symbol::Follow, "Autoscroll",
            "Autoscroll to new lines", &console.autoScroll},
           {"##log_pause", Symbol::Pause, "Pause",
            "Pause: hold the lines shown", &console.paused}}};
}

void draw_log_toolbar(ConsolePanelState &console, float below) noexcept {
  ConsoleFilter &filter = console.filter;
  const float spacing = ImGui::GetStyle().ItemSpacing.x;
  const ImVec2 room = ImGui::GetContentRegionAvail();
  // Clear stays on the toolbar, as in Unity's Console, being the Log's
  // most frequent action; Copy All is in every right-click menu.
  if (ImGui::Button("Clear")) {
    console_capture_clear();
  }
  ImGui::SameLine();
  const float rest = ImGui::GetContentRegionAvail().x;
  const LogToolbarFit fit =
      fit_log_toolbar(filter, room.x, rest, room.y - two_row_height() >= below);
  const float beside = rest - log_tail_width(filter, fit.form) - spacing;
  static_cast<void>(search_field(
      "##ConsoleSearch", "Search", filter.searchText, sizeof(filter.searchText),
      std::max(fit.wraps ? rest : beside, editor_px(40.0F))));
  if (fit.wraps) {
    // The capsule's backing reaches above its segments too.
    ImGui::Dummy(ImVec2(0.0F, capsule_inset()));
    ImGui::SetCursorPosX(ImGui::GetCursorPosX() + capsule_inset());
  } else {
    ImGui::SameLine(0.0F, spacing + capsule_inset());
  }
  draw_level_filter(filter, fit.form);
  ImGui::SameLine(0.0F, spacing + capsule_inset());
  if (fit.form != LogToolbarForm::Few) {
    draw_log_view_toggles(console);
  }
  draw_log_filters(console, fit.form);
}

} // namespace engine::editor
