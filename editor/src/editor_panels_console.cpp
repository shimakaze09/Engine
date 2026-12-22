// Implements the editor Console panel: log view, filters, and the
// non-spamming status indicator shown while the panel is closed.

#include "editor_panels_console.h"

#include "editor_asset_index.h"
#include "editor_console_capture.h"
#include "editor_console_commands.h"
#include "editor_facet_menus.h"
#include "editor_facet_tooltip.h"
#include "editor_log_toolbar.h"
#include "editor_panel_windows.h"
#include "editor_session.h"
#include "editor_theme.h"

#if defined(__clang__) && (defined(__x86_64__) || defined(__i386__)) &&        \
    !defined(__PRFCHWINTRIN_H)
#define __PRFCHWINTRIN_H // NOLINT(bugprone-reserved-identifier)
#endif

#include "imgui.h"
#include "imgui_internal.h"

#include "engine/core/console.h"
#include "engine/core/cvar.h"
#include "engine/core/local_time.h"
#include "engine/core/logging.h"
#include "engine/runtime/world.h"

#include <algorithm>
#include <cfloat>
#include <cstddef>
#include <cstdint>
#include <cstdio>
#include <cstring>
#include <ctime>
#include <string>

namespace engine::editor {

namespace {

/// One color per severity, reused for the row tag and the search-bar
/// toggle buttons so the mapping stays visually consistent.
ImVec4 level_color(core::LogLevel level) noexcept {
  switch (level) {
  case core::LogLevel::Trace:
    return theme_tone_color(ThemeTone::Tertiary);
  case core::LogLevel::Info:
    return theme_tone_color(ThemeTone::Secondary);
  case core::LogLevel::Warning:
    return theme_tone_color(ThemeTone::Warning);
  case core::LogLevel::Error:
  case core::LogLevel::Fatal:
    return theme_tone_color(ThemeTone::Danger);
  default:
    return ImGui::GetStyleColorVec4(ImGuiCol_Text);
  }
}

/// Shows the asset a line names at `path`, its path in the project or on
/// disk, in the Assets panel and the Inspector: the "navigate to source"
/// action for script and asset diagnostics, since there is no OS
/// text-editor integration yet. A path the project lists no asset at, such
/// as one outside it or a file since deleted, selects nothing: what the
/// Inspector edits is the project's.
void select_asset_in_browser(const char *path) noexcept {
  const AssetIndexEntry *entry = asset_index_find(path);
  if (entry != nullptr) {
    content_browser_reveal(*entry);
    return;
  }
  char message[kConsolePathCapacity + 64U] = {};
  std::snprintf(message, sizeof(message), "the project lists no asset at %s",
                path);
  core::log_message(core::LogLevel::Warning, "editor", message);
}

/// Runs an entry's primary navigation action (double-click or the detail
/// pane's button): select the referenced asset/script in the Assets panel,
/// or select the referenced entity in the hierarchy when it safely
/// resolves against the attached world.
void navigate_to_entry(const ConsoleEntry &entry) noexcept {
  if (entry.referenceKind == ConsoleReferenceKind::ScriptLocation ||
      entry.referenceKind == ConsoleReferenceKind::AssetPath) {
    select_asset_in_browser(entry.referencePath);
    return;
  }
  if (entry.entityPersistentId != runtime::kInvalidPersistentId) {
    const runtime::Entity resolved = console_capture_resolve_entity(
        entry.entityPersistentId, editor_session().world);
    if (resolved != runtime::kInvalidEntity) {
      select_entity(resolved, false);
    }
  }
}

/// Draws one entry's row plus its inline navigation controls.
/// Copies `message` up to its first newline into `out` (a Lua traceback
/// carries "\n\t..." frames; the row stays one line and the full text,
/// newlines included, is available in the hover tooltip instead).
void first_line(const char *message, char *out,
                std::size_t outCapacity) noexcept {
  std::size_t i = 0U;
  for (; (i + 1U < outCapacity) && (message[i] != '\0') && (message[i] != '\n');
       ++i) {
    out[i] = message[i];
  }
  out[i] = '\0';
  const bool hasMore = (message[i] != '\0');
  if (hasMore && (i + 4U < outCapacity)) {
    std::snprintf(out + i, outCapacity - i, " [...]");
  }
}

/// Copies every entry the filters show, one line each, oldest first: a
/// plain-text export of what the Log is showing. Built only when asked.
void copy_shown_log(const ConsoleFilter &filter) noexcept {
  std::string copyText;
  const std::size_t count = console_capture_entry_count();
  for (std::size_t i = 0U; i < count; ++i) {
    ConsoleEntry entry{};
    if (!console_capture_get_entry(i, &entry) ||
        !console_filter_matches(filter, entry)) {
      continue;
    }
    char line[kConsoleMessageCapacity + 96] = {};
    std::snprintf(line, sizeof(line), "[%s][%s] %s%s\n",
                  core::log_level_to_string(entry.level), entry.channel,
                  entry.message, (entry.repeatCount > 1U) ? " (repeated)" : "");
    copyText += line;
  }
  ImGui::SetClipboardText(copyText.c_str());
}

/// The items every right-click in the log offers, on a line or not: what
/// the Log's own buttons and toggles do, as Unreal's Output Log offers
/// Clear Log and Copy wherever it is right-clicked.
void draw_log_menu_items(ConsolePanelState &console) noexcept {
  if (menu_item(Symbol::Trash, "Clear")) {
    console_capture_clear();
  }
  if (menu_item("Copy All")) {
    copy_shown_log(console.filter);
  }
  ImGui::Separator();
  for (const LogViewToggle &toggle : log_view_toggles(console)) {
    if (menu_item(toggle.symbol, toggle.label, nullptr, *toggle.on)) {
      *toggle.on = !*toggle.on;
    }
  }
}

/// The menu a right-click on the log's empty space opens; a line's own
/// menu, over the line, ends with the same items.
void draw_log_space_menu(ConsolePanelState &console) noexcept {
  if (!ImGui::BeginPopupContextWindow("log_space_menu",
                                      ImGuiPopupFlags_MouseButtonRight |
                                          ImGuiPopupFlags_NoOpenOverItems)) {
    return;
  }
  draw_log_menu_items(console);
  ImGui::EndPopup();
}

/// The symbol a line's level shows: Error for an error or worse, Warn for
/// a warning, Info for the rest.
Symbol level_symbol(core::LogLevel level) noexcept {
  if (level >= core::LogLevel::Error) {
    return Symbol::Error;
  }
  return (level == core::LogLevel::Warning) ? Symbol::Warn : Symbol::Info;
}

/// When `entry` was logged, on the computer's clock: "HH:MM:SS", as
/// Unity's Console stamps its lines.
void entry_clock(const ConsoleEntry &entry, char *out,
                 std::size_t size) noexcept {
  const std::tm local = core::local_time(
      static_cast<std::time_t>(entry.wallTimeMs / 1000));
  std::snprintf(out, size, "%02d:%02d:%02d", local.tm_hour, local.tm_min,
                local.tm_sec);
}

/// The x where one line's parts start and where they must end.
struct RowCursor final {
  float x = 0.0F;
  float right = 0.0F;
  float top = 0.0F;
  float height = 0.0F;
};

/// Draws `text` at the cursor, vertically centred on the row, in `ink`.
void row_text(ImDrawList *list, const RowCursor &cursor, const char *text,
              ImU32 ink) noexcept {
  const float height = ImGui::CalcTextSize(text).y;
  list->AddText(
      ImVec2(cursor.x, cursor.top + ((cursor.height - height) * 0.5F)), ink,
      text);
}

/// Draws `text` on a rounded chip filled with `fill` at the cursor, and
/// moves the cursor past it and `gap`.
void row_chip(ImDrawList *list, RowCursor &cursor, const char *text,
              ImU32 fill, ImU32 ink, float gap) noexcept {
  const ImVec2 size = ImGui::CalcTextSize(text);
  const float padX = editor_px(6.0F);
  const float chipHeight = size.y + editor_px(4.0F);
  const ImVec2 min(cursor.x, cursor.top + ((cursor.height - chipHeight) * 0.5F));
  const ImVec2 max(min.x + size.x + (padX * 2.0F), min.y + chipHeight);
  list->AddRectFilled(min, max, fill, editor_px(5.0F));
  list->AddText(ImVec2(min.x + padX, min.y + editor_px(2.0F)), ink, text);
  cursor.x = max.x + gap;
}

/// How wide a line's time and its channel's chip are with the gap after
/// each, the same on every line, so that the parts read down in columns.
struct LogColumns final {
  float time = 0.0F;
  float channel = 0.0F;
};

/// The columns of this frame's lines. A digit is not as wide as the next, so
/// the time's holds the widest; the channel's holds the longest name a line
/// usually has, and a longer one pushes its own message along.
LogColumns log_columns() noexcept {
  const float gap = editor_px(10.0F);
  LogColumns columns{};
  for (char d = '0'; d <= '9'; ++d) {
    const char time[] = {d, d, ':', d, d, ':', d, d, '\0'};
    columns.time = std::max(columns.time, ImGui::CalcTextSize(time).x + gap);
  }
  columns.channel = ImGui::CalcTextSize("scripting").x + editor_px(12.0F) + gap;
  return columns;
}

/// Draws one line's parts over the row just submitted: the level's symbol
/// in its tone, the capture time, the channel on a chip, the first line of
/// the message cut to fit, and a count chip for a repeated line. True when
/// the message was cut.
bool draw_entry_parts(const ConsoleEntry &entry, const char *message,
                      const LogColumns &columns) noexcept {
  const ThemeTokens &tokens = current_theme_tokens();
  ImDrawList *list = ImGui::GetWindowDrawList();
  const ImVec2 min = ImGui::GetItemRectMin();
  RowCursor cursor{min.x + editor_px(4.0F), ImGui::GetItemRectMax().x,
                   min.y, ImGui::GetItemRectSize().y};
  const float glyph = editor_px(14.0F);
  draw_symbol(list, level_symbol(entry.level),
              ImVec2(cursor.x, cursor.top + ((cursor.height - glyph) * 0.5F)),
              glyph, ImGui::GetColorU32(level_color(entry.level)));
  cursor.x += glyph + editor_px(10.0F);
  char time[24] = {};
  entry_clock(entry, time, sizeof(time));
  row_text(list, cursor, time, theme_color_u32(tokens.textTertiary));
  cursor.x += columns.time;
  const float messageStart = cursor.x + columns.channel;
  row_chip(list, cursor, entry.channel, theme_color_u32(tokens.control),
           theme_color_u32(tokens.textSecondary), editor_px(10.0F));
  cursor.x = std::max(cursor.x, messageStart);
  float end = cursor.right - editor_px(6.0F);
  char count[24] = {};
  if (entry.repeatCount > 1U) {
    // U+00D7, the multiplication sign, as UTF-8.
    std::snprintf(count, sizeof(count), "\xC3\x97%u", entry.repeatCount);
    end -= ImGui::CalcTextSize(count).x + editor_px(12.0F) + editor_px(8.0F);
  }
  const ImVec2 size = ImGui::CalcTextSize(message);
  const float textY = cursor.top + ((cursor.height - size.y) * 0.5F);
  ImGui::RenderTextEllipsis(list, ImVec2(cursor.x, textY),
                            ImVec2(end, textY + size.y), end, message,
                            message + std::strlen(message), &size);
  if (count[0] != '\0') {
    RowCursor badge = cursor;
    badge.x = end + editor_px(8.0F);
    row_chip(list, badge, count, theme_color_u32(tokens.control),
             theme_color_u32(tokens.textSecondary), 0.0F);
  }
  return (cursor.x + size.x) > end;
}

/// The line as text, as Copy All writes it: its time, level and channel,
/// the first line of `message`, and a repeat's count.
void entry_text(const ConsoleEntry &entry, const char *message, char *out,
                std::size_t size) noexcept {
  char time[24] = {};
  entry_clock(entry, time, sizeof(time));
  char header[sizeof(time) + kConsoleChannelCapacity + 16U] = {};
  std::snprintf(header, sizeof(header), "%s [%-7s] %s", time,
                core::log_level_to_string(entry.level), entry.channel);
  if (entry.repeatCount > 1U) {
    std::snprintf(out, size, "%s  %s  (x%u)", header, message,
                  entry.repeatCount);
  } else {
    std::snprintf(out, size, "%s  %s", header, message);
  }
}

/// A line's height: the channel's chip and a pixel around it, closer than a
/// control's, so a panel under the views still shows several lines.
float log_row_height() noexcept {
  return ImGui::GetFontSize() + editor_px(6.0F);
}

/// The gap between two lines.
float log_row_gap() noexcept { return editor_px(2.0F); }

/// An error's row is tinted, so a failure stands out of a long log.
void draw_error_tint(const ConsoleEntry &entry) noexcept {
  if (entry.level < core::LogLevel::Error) {
    return;
  }
  const ImVec2 at = ImGui::GetCursorScreenPos();
  const ImU32 danger = theme_color_u32(current_theme_tokens().danger);
  ImGui::GetWindowDrawList()->AddRectFilled(
      at,
      ImVec2(at.x + ImGui::GetContentRegionAvail().x, at.y + log_row_height()),
      (danger & ~IM_COL32_A_MASK) | (36U << IM_COL32_A_SHIFT), editor_px(6.0F));
}

/// The line's right-click menu: its source's or entity's navigation, Copy
/// Message, then the Log's own items.
void draw_entry_menu(const ConsoleEntry &entry) noexcept {
  if (!ImGui::BeginPopupContextItem("entry_context")) {
    return;
  }
  if (entry.referenceKind == ConsoleReferenceKind::ScriptLocation) {
    char pathLine[kConsolePathCapacity + 16] = {};
    std::snprintf(pathLine, sizeof(pathLine), "%s:%d", entry.referencePath,
                  entry.referenceLine);
    if (menu_item("Select Script in Assets")) {
      select_asset_in_browser(entry.referencePath);
    }
    if (menu_item("Copy path:line")) {
      ImGui::SetClipboardText(pathLine);
    }
  } else if (entry.referenceKind == ConsoleReferenceKind::AssetPath) {
    if (menu_item("Select Asset")) {
      select_asset_in_browser(entry.referencePath);
    }
    if (menu_item("Copy Path")) {
      ImGui::SetClipboardText(entry.referencePath);
    }
  }
  if (entry.entityPersistentId != runtime::kInvalidPersistentId) {
    const runtime::Entity resolved = console_capture_resolve_entity(
        entry.entityPersistentId, editor_session().world);
    const bool canSelect = (resolved != runtime::kInvalidEntity);
    if (menu_item("Select Entity", nullptr, false, canSelect)) {
      select_entity(resolved, false);
    }
  }
  if (menu_item("Copy Message")) {
    ImGui::SetClipboardText(entry.message);
  }
  ImGui::Separator();
  draw_log_menu_items(editor_session().console);
  ImGui::EndPopup();
}

void draw_entry_row(const ConsoleEntry &entry, std::size_t rowIndex,
                    const LogColumns &columns) noexcept {
  ImGui::PushID(static_cast<int>(rowIndex));
  char messageLine[kConsoleMessageCapacity] = {};
  first_line(entry.message, messageLine, sizeof(messageLine));
  char label[kConsoleMessageCapacity + 96] = {};
  entry_text(entry, messageLine, label, sizeof(label));

  const bool hasNavigation =
      (entry.referenceKind != ConsoleReferenceKind::None) ||
      (entry.entityPersistentId != runtime::kInvalidPersistentId);
  draw_error_tint(entry);
  // The row's text goes to ImGui's log as one line, as Copy All writes it.
  const ImVec2 rowStart = ImGui::GetCursorScreenPos();
  ImGui::LogRenderedText(&rowStart, label);
  ImGui::PushStyleVar(ImGuiStyleVar_ItemSpacing,
                      ImVec2(ImGui::GetStyle().ItemSpacing.x, log_row_gap()));
  const bool clicked =
      ImGui::Selectable("##entry", false, ImGuiSelectableFlags_AllowDoubleClick,
                        ImVec2(0.0F, log_row_height()));
  ImGui::PopStyleVar();
  if (clicked && hasNavigation &&
      ImGui::IsMouseDoubleClicked(ImGuiMouseButton_Left)) {
    navigate_to_entry(entry);
  }
  const bool cut = draw_entry_parts(entry, messageLine, columns);
  // What the line does not show: the rest of a long message, or the lines
  // under its first, such as a Lua traceback.
  if (cut || entry.truncated || (std::strchr(entry.message, '\n') != nullptr)) {
    show_item_tooltip("%s%s", entry.message,
                      entry.truncated ? "\n[...diagnostic truncated...]" : "");
  }
  draw_entry_menu(entry);
  ImGui::PopID();
}

/// Tab completes the word under the cursor; Up and Down step through the
/// commands entered before.
int command_line_callback(ImGuiInputTextCallbackData *data) noexcept {
  ConsolePanelState *console = static_cast<ConsolePanelState *>(data->UserData);
  const char *replacement = nullptr;
  char completed[kConsoleCommandCapacity] = {};
  if (data->EventFlag == ImGuiInputTextFlags_CallbackCompletion) {
    char candidates[512] = {};
    const std::size_t matches =
        complete_console_line(data->Buf, completed, sizeof(completed),
                              candidates, sizeof(candidates));
    if (matches > 1U) {
      core::log_message(core::LogLevel::Info, "console", candidates);
    }
    if (matches > 0U) {
      replacement = completed;
    }
  } else if (data->EventFlag == ImGuiInputTextFlags_CallbackHistory) {
    replacement = (data->EventKey == ImGuiKey_UpArrow)
                      ? console->history.older()
                      : console->history.newer();
  }
  if ((replacement != nullptr) && (std::strcmp(replacement, data->Buf) != 0)) {
    data->DeleteChars(0, data->BufTextLen);
    data->InsertChars(0, replacement);
  }
  return 0;
}

/// The command line's face over the field just drawn from `at`: the
/// prompt's chevron in its leading room and, while it is empty and idle,
/// the Tab key that completes, as a key cap at its end.
void draw_command_face(ImVec2 at, float lead, bool idleEmpty) noexcept {
  const ImVec2 max = ImGui::GetItemRectMax();
  const float glyph = ImGui::GetFontSize() * 0.8F;
  const float middle = (at.y + max.y) * 0.5F;
  ImDrawList *list = ImGui::GetWindowDrawList();
  const ThemeTokens &t = current_theme_tokens();
  draw_symbol(list, Symbol::ChevronRight,
              ImVec2(at.x + ((lead - glyph) * 0.5F), middle - (glyph * 0.5F)),
              glyph, theme_color_u32(t.textTertiary));
  if (!idleEmpty) {
    return;
  }
  const ImVec2 size = ImGui::CalcTextSize("Tab");
  const float inset = editor_px(5.0F);
  const ImVec2 capMax(max.x - editor_px(6.0F), middle + (size.y * 0.5F) + 2.0F);
  const ImVec2 capMin(capMax.x - size.x - (inset * 2.0F),
                      middle - (size.y * 0.5F) - 2.0F);
  list->AddRect(capMin, capMax, theme_color_u32(t.hairlineStrong),
                editor_px(4.0F));
  list->AddText(ImVec2(capMin.x + inset, middle - (size.y * 0.5F)),
                theme_color_u32(t.textTertiary), "Tab");
}

/// The command line under the log, a prompt's chevron before it: Enter
/// runs the line through the console, whose output reaches the log above
/// it, and Tab completes the word typed.
void draw_command_line(ConsolePanelState &console) noexcept {
  ImGui::Separator();
  if (console.focusCommandLine) {
    ImGui::SetKeyboardFocusHere();
    console.focusCommandLine = false;
  }
  ImGui::SetNextItemWidth(-FLT_MIN);
  constexpr ImGuiInputTextFlags kFlags =
      ImGuiInputTextFlags_EnterReturnsTrue |
      ImGuiInputTextFlags_CallbackCompletion |
      ImGuiInputTextFlags_CallbackHistory;
  const ImVec2 at = ImGui::GetCursorScreenPos();
  const float lead = ImGui::GetFontSize() * 1.8F;
  ImGui::PushStyleVar(ImGuiStyleVar_FramePadding,
                      ImVec2(lead, ImGui::GetStyle().FramePadding.y));
  const bool entered = ImGui::InputTextWithHint(
      "##ConsoleCommand", "Run a command (help lists them)",
      console.commandLine, sizeof(console.commandLine), kFlags,
      &command_line_callback, &console);
  ImGui::PopStyleVar();
  draw_command_face(at, lead,
                    !ImGui::IsItemActive() && (console.commandLine[0] == '\0'));
  if (!entered) {
    return;
  }
  if (console.commandLine[0] != '\0') {
    console.history.push(console.commandLine);
    static_cast<void>(run_console_line(
        console.commandLine, editor_session().playState != PlayState::Stopped));
    console.scrollToEnd = true;
  }
  console.commandLine[0] = '\0';
  console.history.reset_cursor();
  // Enter leaves the field; the next command goes straight in.
  ImGui::SetKeyboardFocusHere(-1);
}

/// What the command line under the lines takes: the gap after the lines,
/// the separator and the gap after it, then the field.
float command_line_height() noexcept {
  const ImGuiStyle &style = ImGui::GetStyle();
  return (2.0F * style.ItemSpacing.y) + std::max(style.SeparatorSize, 1.0F) +
         ImGui::GetFrameHeight();
}

/// What the toolbar leaves under it at least, where the panel's height
/// lets it choose: the command line and a few lines.
float least_below_toolbar() noexcept {
  constexpr float kLinesInSight = 5.0F;
  return ImGui::GetStyle().ItemSpacing.y + command_line_height() +
         (kLinesInSight * (log_row_height() + log_row_gap()));
}

/// Draws the first `visibleCount` captured lines that pass the filter.
void draw_log_lines(const ConsolePanelState &console,
                    std::size_t visibleCount) noexcept {
  const LogColumns columns = log_columns();
  // Collapse groups every identical line wherever it falls, first-seen
  // order, as Unity's Console does; off, each captured entry draws on its
  // own (a back-to-back repeat still shows its count).
  if (console.collapseView) {
    static ConsoleCollapser collapser{};
    collapser.clear();
    for (std::size_t i = 0U; i < visibleCount; ++i) {
      ConsoleEntry entry{};
      if (!console_capture_get_entry(i, &entry)) {
        break;
      }
      if (console_filter_matches(console.filter, entry)) {
        collapser.add(entry, i);
      }
    }
    for (std::size_t group = 0U; group < collapser.size(); ++group) {
      ConsoleEntry entry{};
      const std::size_t index = collapser.first_index(group);
      if (console_capture_get_entry(index, &entry)) {
        entry.repeatCount = collapser.total(group);
        draw_entry_row(entry, index, columns);
      }
    }
  } else {
    for (std::size_t i = 0U; i < visibleCount; ++i) {
      ConsoleEntry entry{};
      if (!console_capture_get_entry(i, &entry)) {
        break;
      }
      if (console_filter_matches(console.filter, entry)) {
        draw_entry_row(entry, i, columns);
      }
    }
  }
}

} // namespace

void draw_console_panel() noexcept {
  ConsolePanelState &console = editor_session().console;
  bool &autoScroll = console.autoScroll;
  bool &paused = console.paused;
  std::size_t &pausedEntryCount = console.pausedEntryCount;

  if (!panel_shown(EditorPanel::Log)) {
    return;
  }
  if (console.focusRequested) {
    ImGui::SetNextWindowFocus();
    console.focusRequested = false;
  }
  // The Log is the editor's log centre, named as Unreal's Output Log is,
  // apart from any operating-system console. The window itself never
  // scrolls: its lines scroll in the region below, between the toolbar and
  // the command line, which fill it.
  if (!begin_panel(EditorPanel::Log, ImGuiWindowFlags_NoScrollbar |
                                         ImGuiWindowFlags_NoScrollWithMouse)) {
    return;
  }
  // A new layout begins the Log once behind the tab in front of it, and what
  // was logged by then nobody has seen.
  if (panel_on_screen(EditorPanel::Log)) {
    console_capture_mark_seen();
  }

  draw_log_toolbar(console, least_below_toolbar());
  ImGui::Separator();

  const std::size_t liveCount = console_capture_entry_count();
  if (!paused) {
    pausedEntryCount = liveCount;
  }
  const std::size_t visibleCount =
      (pausedEntryCount < liveCount) ? pausedEntryCount : liveCount;

  // The lines fill what the command line under them leaves.
  ImGui::BeginChild("##ConsoleScroll", ImVec2(0.0F, -command_line_height()),
                    false, ImGuiWindowFlags_HorizontalScrollbar);

  draw_log_lines(console, visibleCount);

  if ((autoScroll && !paused &&
       (ImGui::GetScrollY() >= ImGui::GetScrollMaxY() - 1.0F)) ||
      console.scrollToEnd) {
    ImGui::SetScrollHereY(1.0F);
    console.scrollToEnd = false;
  }

  draw_log_space_menu(console);
  ImGui::EndChild();
  draw_command_line(console);
  ImGui::End();
}

float console_status_indicator_width() noexcept {
  char status[64] = {};
  if (!format_console_status(console_capture_unseen_error_count(),
                             console_capture_unseen_warning_count(), status,
                             sizeof(status))) {
    return 0.0F;
  }
  return ImGui::CalcTextSize(status).x;
}

void draw_console_status_indicator() noexcept {
  const std::uint32_t errors = console_capture_unseen_error_count();
  char status[64] = {};
  if (!format_console_status(errors, console_capture_unseen_warning_count(),
                             status, sizeof(status))) {
    return;
  }
  ImGui::PushStyleColor(ImGuiCol_Text,
                        level_color((errors > 0U) ? core::LogLevel::Error
                                                  : core::LogLevel::Warning));
  const bool clicked =
      ImGui::Selectable(status, false, ImGuiSelectableFlags_None,
                        ImVec2(ImGui::CalcTextSize(status).x, 0.0F));
  ImGui::PopStyleColor();
  if (ImGui::IsItemHovered()) {
    show_tooltip("Open the Log");
  }
  if (clicked) {
    show_panel(EditorPanel::Log);
    editor_session().console.focusRequested = true;
  }
}

} // namespace engine::editor
