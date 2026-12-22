// Implements the project hub's Projects page: its header, the recent
// projects' rows and what stands in their place when there are none.

#include "editor_hub_projects_page.h"

#include "imgui.h"
#include "imgui_internal.h"

#include <algorithm>
#include <cstdio>
#include <ctime>
#include <filesystem>
#include <string>
#include <system_error>

#include "engine/core/platform.h"
#include "engine/core/string_util.h"

#include "editor_facet_controls.h"
#include "editor_facet_menus.h"
#include "editor_hub_gallery.h"
#include "editor_recent_projects.h"
#include "editor_session.h"
#include "editor_theme.h"

namespace engine::editor {

namespace {

constexpr const char *kRowMenu = "##project_menu";

/// One recent project's row: what it shows and where it is drawn.
struct ProjectRow final {
  const char *path = "";
  /// Room for any file's name, longer than a project's own may be: the row
  /// cuts it where it does not fit.
  char name[256] = {};
  char opened[32] = {};
  bool missing = false;
  ImVec2 min{};
  ImVec2 max{};
};

/// The room inside a row at its ends, and between its columns.
float row_padding() noexcept { return editor_px(12.0F); }

/// A row holds its badge with the same room above and below as beside it.
float badge_side() noexcept { return editor_px(40.0F); }
float row_height() noexcept { return badge_side() + (row_padding() * 2.0F); }

/// `text` in `color` from `at`, cut with an ellipsis at `right`, and
/// logged whole.
void draw_cut_text(const char *text, ImVec2 at, float right,
                   ImVec4 color) noexcept {
  ImGui::PushStyleColor(ImGuiCol_Text, color);
  ImGui::RenderTextEllipsis(ImGui::GetWindowDrawList(), at,
                            ImVec2(right, at.y + ImGui::GetTextLineHeight()),
                            right, text, nullptr, nullptr);
  ImGui::PopStyleColor();
}

/// Opens the folder of the project at `path` in the system's file manager.
void show_project_folder(const char *path) noexcept {
  std::error_code ec{};
  std::filesystem::path folder(path);
  if (!std::filesystem::is_directory(folder, ec)) {
    folder = folder.parent_path();
  }
  static_cast<void>(core::platform_show_folder(folder.string().c_str()));
}

/// The row's menu, from its "..." button or a right-click on it. Returns
/// whether Open was chosen; Remove is left in `*remove`.
bool draw_row_menu(const ProjectRow &row, bool *remove) noexcept {
  if (!ImGui::BeginPopup(kRowMenu)) {
    return false;
  }
  const bool open =
      menu_item(Symbol::FolderOpen, "Open", nullptr, false, !row.missing);
  if (menu_item(Symbol::Reveal, "Show in File Manager", nullptr, false,
                !row.missing)) {
    show_project_folder(row.path);
  }
  if (menu_item(Symbol::Link, "Copy Path")) {
    ImGui::SetClipboardText(row.path);
  }
  ImGui::Separator();
  *remove = menu_item(Symbol::Close, "Remove from List");
  ImGui::SetItemTooltip("The project stays on disk");
  ImGui::EndPopup();
  return open;
}

/// The project's name over its path, or over "Missing:" and the path for
/// one that is gone, up to `right`.
void draw_row_text(const ProjectRow &row, float right) noexcept {
  const float line = ImGui::GetTextLineHeight();
  const float gap = editor_px(5.0F);
  const float x = row.min.x + badge_side() + (row_padding() * 2.0F);
  const float top =
      row.min.y + ((row.max.y - row.min.y - (line * 2.0F) - gap) * 0.5F);
  push_title_font();
  draw_cut_text(row.name, ImVec2(x, top), right,
                theme_color_vec4(current_theme_tokens().text));
  pop_title_font();
  char path[kMaxRecentPathLength + 16U] = {};
  std::snprintf(path, sizeof(path), "%s%s", row.missing ? "Missing: " : "",
                row.path);
  draw_cut_text(
      path, ImVec2(x, top + line + gap), right,
      theme_tone_color(row.missing ? ThemeTone::Warning : ThemeTone::Tertiary));
}

/// When the project was last opened and the button for its menu, at the
/// row's end. Returns where they start.
float draw_row_end(const ProjectRow &row) noexcept {
  const float side = ImGui::GetFrameHeight();
  const float middle = (row.min.y + row.max.y) * 0.5F;
  ImGui::SetCursorScreenPos(
      ImVec2(row.max.x - row_padding() - side, middle - (side * 0.5F)));
  SymbolButton more{};
  more.id = "##more";
  more.symbol = Symbol::More;
  more.tooltip = "More";
  if (symbol_button(more)) {
    ImGui::OpenPopup(kRowMenu);
  }
  const ImVec2 size = ImGui::CalcTextSize(row.opened);
  const float start = row.max.x - (row_padding() * 2.0F) - side - size.x;
  ImGui::RenderText(ImVec2(start, middle - (size.y * 0.5F)), row.opened);
  return start - row_padding();
}

/// One recent project's row across the window. Returns whether it asked to
/// be opened: by a click on it or its menu's Open; Remove is left in
/// `*remove`.
bool draw_project_row(ProjectRow *row, bool *remove) noexcept {
  row->min = ImGui::GetCursorScreenPos();
  const ImVec2 size(ImGui::GetContentRegionAvail().x, row_height());
  row->max = ImVec2(row->min.x + size.x, row->min.y + size.y);
  ImGui::SetNextItemAllowOverlap();
  const bool clicked = ImGui::InvisibleButton("##project", size);
  // The row stays lit under its own button and menu.
  const bool lit = ImGui::IsPopupOpen(kRowMenu) ||
                   (ImGui::IsWindowHovered() &&
                    ImGui::IsMouseHoveringRect(row->min, row->max));
  if (ImGui::IsItemHovered() &&
      ImGui::IsMouseReleased(ImGuiMouseButton_Right)) {
    ImGui::OpenPopup(kRowMenu);
  }
  if (row->missing) {
    ImGui::SetItemTooltip("Nothing is at this path now: the project was "
                          "moved or deleted, or is on a drive that is not "
                          "connected.");
  }
  ImDrawList *list = ImGui::GetWindowDrawList();
  if (lit) {
    list->AddRectFilled(row->min, row->max,
                        theme_color_u32(current_theme_tokens().hover),
                        editor_px(10.0F));
  }
  draw_project_badge(
      list, row->name, row->missing,
      ImVec2(row->min.x + row_padding(), row->min.y + row_padding()),
      badge_side());
  ImGui::PushStyleColor(ImGuiCol_Text, theme_tone_color(ThemeTone::Tertiary));
  const float textEnd = draw_row_end(*row);
  ImGui::PopStyleColor();
  draw_row_text(*row, textEnd);
  const bool open = draw_row_menu(*row, remove);
  // The row's own extent, laid out again so the next row starts close under
  // it rather than after the last thing drawn on it.
  ImGui::SetCursorScreenPos(row->min);
  ImGui::PushStyleVar(ImGuiStyleVar_ItemSpacing, ImVec2(0.0F, editor_px(2.0F)));
  ImGui::Dummy(size);
  ImGui::PopStyleVar();
  return open || (clicked && !row->missing);
}

/// Whether the search leaves the recent project `row` listed.
bool search_keeps(const ProjectsPageState &state,
                  const ProjectRow &row) noexcept {
  return core::contains_ignoring_case(row.name, state.search) ||
         core::contains_ignoring_case(row.path, state.search);
}

/// The rows the search keeps, one under another, and what one asked for.
void draw_project_rows(const ProjectsPageState &state,
                       ProjectsPageAnswer *answer) noexcept {
  const std::size_t count = recent_list_count(&recent_projects());
  const std::time_t now = std::time(nullptr);
  bool any = false;
  // A copy of the path: taking a project off the list moves the others.
  char removed[kMaxRecentPathLength] = {};
  for (std::size_t i = 0U; i < count; ++i) {
    ProjectRow row{};
    row.path = recent_list_at(&recent_projects(), i);
    row.missing = recent_project_missing(i);
    if (!project_display_name(row.path, row.name, sizeof(row.name))) {
      std::snprintf(row.name, sizeof(row.name), "(unnamed)");
    }
    if (!search_keeps(state, row)) {
      continue;
    }
    any = true;
    describe_time_since(
        static_cast<std::time_t>(recent_list_time_at(&recent_projects(), i)),
        now, row.opened, sizeof(row.opened));
    bool remove = false;
    ImGui::PushID(static_cast<int>(i));
    if (draw_project_row(&row, &remove)) {
      answer->ask = ProjectsPageAsk::OpenProject;
      std::snprintf(answer->path, sizeof(answer->path), "%s", row.path);
    }
    ImGui::PopID();
    if (remove) {
      std::snprintf(removed, sizeof(removed), "%s", row.path);
    }
  }
  if (!any) {
    // Under the page's title, where a row's badge would be.
    ImGui::SetCursorPosX(ImGui::GetCursorPosX() + row_padding());
    ImGui::TextDisabled("No project matches \"%s\".", state.search);
  }
  if (removed[0] != '\0') {
    recent_list_remove(&recent_projects(), removed);
  }
}

/// `text` centred across the window at the cursor's height.
void centered_text(const char *text, float width) noexcept {
  ImGui::SetCursorPosX(ImGui::GetCursorPosX() +
                       ((width - ImGui::CalcTextSize(text).x) * 0.5F));
  ImGui::TextUnformatted(text);
}

/// What the page shows with no project listed: that there is none, how to
/// get one, and the samples.
void draw_no_projects(ProjectsPageAnswer *answer) noexcept {
  const ImVec2 avail = ImGui::GetContentRegionAvail();
  const float glyph = editor_px(44.0F);
  const ImVec2 at = ImGui::GetCursorScreenPos();
  const float top = std::max(avail.y * 0.28F, editor_px(16.0F));
  draw_symbol(ImGui::GetWindowDrawList(), Symbol::Folder,
              ImVec2(at.x + ((avail.x - glyph) * 0.5F), at.y + top), glyph,
              theme_color_u32(current_theme_tokens().textTertiary));
  ImGui::Dummy(ImVec2(0.0F, top + glyph + editor_px(8.0F)));
  push_title_font(1.2F);
  centered_text("No projects yet", avail.x);
  pop_title_font();
  ImGui::PushStyleColor(ImGuiCol_Text, theme_tone_color(ThemeTone::Secondary));
  centered_text("Create one from a template, or open one you have on disk.",
                avail.x);
  ImGui::PopStyleColor();
  ImGui::Dummy(ImVec2(0.0F, editor_px(6.0F)));
  constexpr const char *kSamples = "Look at the Samples";
  const float button = ImGui::CalcTextSize(kSamples).x +
                       (ImGui::GetStyle().FramePadding.x * 2.0F);
  ImGui::SetCursorPosX(ImGui::GetCursorPosX() + ((avail.x - button) * 0.5F));
  if (ImGui::Button(kSamples)) {
    answer->ask = ProjectsPageAsk::Samples;
  }
}

/// The page's title, with the search, Open... and New Project..., the
/// accent button, at the other end of its line.
void draw_page_header(ProjectsPageState *state, bool dialogOpen,
                      ProjectsPageAnswer *answer) noexcept {
  const float width = ImGui::GetContentRegionAvail().x;
  const ImVec2 at = ImGui::GetCursorScreenPos();
  draw_hub_title("Projects", nullptr);
  const ImVec2 after = ImGui::GetCursorScreenPos();
  const float titleEnd = at.x + editor_px(140.0F);
  const ImGuiStyle &style = ImGui::GetStyle();
  const float buttons = ImGui::CalcTextSize("New Project...").x +
                        ImGui::CalcTextSize("Open...").x +
                        (style.FramePadding.x * 4.0F) +
                        (style.ItemSpacing.x * 2.0F);
  const float right = at.x + width;
  const float search = std::min(editor_px(240.0F), right - buttons - titleEnd);
  if (search >= editor_px(100.0F)) {
    ImGui::SetCursorScreenPos(ImVec2(right - buttons - search, at.y));
    static_cast<void>(search_field("##project_search", "Search projects",
                                   state->search, sizeof(state->search),
                                   search));
  }
  ImGui::SetCursorScreenPos(
      ImVec2(right - buttons + style.ItemSpacing.x, at.y));
  ImGui::BeginDisabled(dialogOpen);
  if (ImGui::Button("Open...")) {
    answer->ask = ProjectsPageAsk::OpenFromDisk;
  }
  ImGui::EndDisabled();
  ImGui::SameLine();
  if (primary_button("New Project...")) {
    answer->ask = ProjectsPageAsk::NewProject;
  }
  ImGui::SetCursorScreenPos(after);
}

} // namespace

ProjectsPageAnswer draw_projects_page(ProjectsPageState *state,
                                      const char *error,
                                      bool dialogOpen) noexcept {
  ProjectsPageAnswer answer{};
  draw_page_header(state, dialogOpen, &answer);
  draw_hub_notice(error);
  // The rows reach past the page's text by their own padding on both
  // sides, so a badge lines up with the title and a row's button with the
  // page's.
  const float reach = row_padding();
  const float width = ImGui::GetContentRegionAvail().x + (reach * 2.0F);
  ImGui::SetCursorPosX(ImGui::GetCursorPosX() - reach);
  ImGui::BeginChild("##recent", ImVec2(width, 0.0F));
  if (recent_list_count(&recent_projects()) == 0U) {
    draw_no_projects(&answer);
  } else {
    draw_project_rows(*state, &answer);
  }
  ImGui::EndChild();
  return answer;
}

} // namespace engine::editor
