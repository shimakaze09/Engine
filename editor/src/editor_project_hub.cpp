// Implements the project hub: the recent-projects list, opening a
// project by its document, creating one from a template, and the
// full-viewport screen that offers them, a sidebar of its pages
// (Projects, New Project, Samples) beside the page shown.

#include "editor_project_hub.h"

#if defined(__clang__) && (defined(__x86_64__) || defined(__i386__)) &&        \
    !defined(__PRFCHWINTRIN_H)
#define __PRFCHWINTRIN_H // NOLINT(bugprone-reserved-identifier)
#endif

#include "imgui.h"

#include <algorithm>
#include <cfloat>
#include <cstdint>
#include <cstdio>
#include <cstring>
#include <filesystem>
#include <memory>
#include <new>
#include <span>
#include <string>
#include <system_error>

#include "engine/content/project_document.h"
#include "engine/core/platform.h"
#include "engine/engine.h"
#include "engine/project.h"

#include "editor_facet_controls.h"
#include "editor_hub_gallery.h"
#include "editor_play_mode.h"
#include "editor_scene_document.h"
#include "editor_session.h"
#include "editor_theme.h"
#include "editor_window_frame.h"

namespace engine::editor {

namespace {

namespace fs = std::filesystem;

/// The page the hub shows beside its sidebar.
enum class HubPage : std::uint8_t {
  Projects,
  NewProject,
  Samples,
};

/// The hub's per-session state.
struct HubState final {
  char error[1024] = {};
  /// A failed open the author has not acknowledged: drawn as a modal
  /// while a project is open, where the hub and its inline error are not.
  bool openErrorPending = false;
  HubPage page = HubPage::Projects;
  /// The template the New Project page has chosen, into project_templates().
  std::size_t templateIndex = 0U;
  char newName[content::kProjectNameCapacity] = {};
  char newLocation[kProjectOsPathCapacity] = {};
  core::FileDialogTicket openDialog = core::kNoFileDialog;
  core::FileDialogTicket folderDialog = core::kNoFileDialog;
  /// The sample beside the executable, looked for once a session rather
  /// than every frame the Samples page draws; "" when there is none.
  bool samplesChecked = false;
  char samplePath[kMaxRecentPathLength] = {};
};

HubState g_hub{};
/// Kept whole: a project that is not found stays listed, marked, as Unity
/// Hub and Godot's project manager keep one, so a project on a drive that
/// is not connected comes back with it.
RecentList g_recentProjects{"editor_recent_projects.json", "projects",
                            kMaxRecentEntries, nullptr};

/// Which recent projects were not found, checked when the list's entries
/// change rather than every frame: a path on a network drive that is gone
/// can stall each check.
struct MissingCache final {
  char checked[kMaxRecentEntries][kMaxRecentPathLength] = {};
  std::size_t count = 0U;
  bool valid = false;
  bool missing[kMaxRecentEntries] = {};
};

MissingCache g_missing{};

void refresh_missing(std::size_t count) noexcept {
  bool same = g_missing.valid && (g_missing.count == count);
  for (std::size_t i = 0U; same && (i < count); ++i) {
    same = std::strcmp(g_missing.checked[i],
                       recent_list_at(&g_recentProjects, i)) == 0;
  }
  if (same) {
    return;
  }
  g_missing.valid = true;
  g_missing.count = count;
  for (std::size_t i = 0U; i < count; ++i) {
    const char *path = recent_list_at(&g_recentProjects, i);
    std::snprintf(g_missing.checked[i], sizeof(g_missing.checked[i]), "%s",
                  path);
    g_missing.missing[i] = !recent_entry_exists(path);
  }
}

/// Records the last failure; "" forgets it, and any failed open with it.
void set_error(const char *text) noexcept {
  std::snprintf(g_hub.error, sizeof(g_hub.error), "%s",
                (text != nullptr) ? text : "");
  if (g_hub.error[0] == '\0') {
    g_hub.openErrorPending = false;
  }
}

/// The directory a new project is suggested in: the one holding the most
/// recent project, so projects made one after another land together.
void suggest_location() noexcept {
  if (g_hub.newLocation[0] != '\0') {
    return;
  }
  const char *latest = recent_list_at(&g_recentProjects, 0U);
  if (latest[0] == '\0') {
    return;
  }
  std::error_code ec{};
  fs::path project(latest);
  if (!fs::is_directory(project, ec)) {
    project = project.parent_path();
  }
  const std::string parent = project.parent_path().string();
  if (parent.size() < sizeof(g_hub.newLocation)) {
    std::memcpy(g_hub.newLocation, parent.c_str(), parent.size() + 1U);
  }
}

/// Takes a finished dialog's chosen path into `out`; true when one was
/// chosen. A dialog still open, or cancelled, gives nothing.
bool take_dialog(core::FileDialogTicket *ticket, char *out,
                 std::size_t capacity) noexcept {
  if (*ticket == core::kNoFileDialog) {
    return false;
  }
  core::FileDialogResult result{};
  const core::FileDialogPoll poll =
      core::platform_take_file_dialog_result(*ticket, &result);
  if (poll == core::FileDialogPoll::Pending) {
    return false;
  }
  *ticket = core::kNoFileDialog;
  if ((poll != core::FileDialogPoll::Ready) ||
      (result.outcome != core::FileDialogOutcome::Chosen) ||
      (std::strlen(result.path) >= capacity)) {
    return false;
  }
  std::snprintf(out, capacity, "%s", result.path);
  return true;
}

/// A recent project's row: what it needs to draw and what it chose.
struct RecentRow final {
  const char *path = "";
  bool missing = false;
  float height = 0.0F;
  float padding = 0.0F;
};

/// The badge at a row's left: the project's folder symbol on a soft
/// accent square, quiet for a project that is gone.
void draw_project_badge(const RecentRow &row, ImVec2 rowMin) noexcept {
  const ThemeTokens &t = current_theme_tokens();
  const AccentColors accent = current_accent_colors();
  const float badge = ImGui::GetTextLineHeight() * 1.6F;
  const ImVec2 min(rowMin.x + row.padding,
                   rowMin.y + ((row.height - badge) * 0.5F));
  ImDrawList *list = ImGui::GetWindowDrawList();
  list->AddRectFilled(min, ImVec2(min.x + badge, min.y + badge),
                      theme_color_u32(row.missing ? t.control : accent.soft),
                      ImGui::GetStyle().FrameRounding);
  const float glyph = badge * 0.6F;
  draw_symbol(list, Symbol::Folder,
              ImVec2(min.x + ((badge - glyph) * 0.5F),
                     min.y + ((badge - glyph) * 0.5F)),
              glyph,
              theme_color_u32(row.missing ? t.textTertiary : accent.text));
}

/// The project's name over its location, as items so they read and log as
/// text; "Missing:" and the path for a project that is gone.
void draw_project_text(const RecentRow &row, ImVec2 rowMin) noexcept {
  char name[content::kProjectNameCapacity] = {};
  if (!project_display_name(row.path, name, sizeof(name))) {
    std::snprintf(name, sizeof(name), "(unnamed)");
  }
  const float line = ImGui::GetTextLineHeight();
  const float textX = rowMin.x + row.padding + (line * 1.6F) + row.padding;
  ImGui::SetCursorScreenPos(ImVec2(textX, rowMin.y + row.padding));
  ImGui::TextUnformatted(name);
  ImGui::SetCursorScreenPos(ImVec2(
      textX, rowMin.y + row.padding + line + ImGui::GetStyle().ItemSpacing.y));
  if (row.missing) {
    ImGui::TextColored(theme_tone_color(ThemeTone::Warning), "Missing: %s",
                       row.path);
    ImGui::SetItemTooltip("Nothing is at this path now: the project was "
                          "moved or deleted, or is on a drive that is not "
                          "connected. Remove drops it from this list.");
  } else {
    ImGui::TextDisabled("%s", row.path);
  }
}

/// Open and Remove at the row's end, centred on it. Returns which was
/// clicked: 1 Open, 2 Remove, 0 neither.
int draw_project_actions(const RecentRow &row, ImVec2 rowMin,
                         float rowWidth) noexcept {
  const ImGuiStyle &style = ImGui::GetStyle();
  const float buttons = ImGui::CalcTextSize("Open").x +
                        ImGui::CalcTextSize("Remove").x +
                        (style.FramePadding.x * 4.0F) + style.ItemSpacing.x;
  ImGui::SetCursorScreenPos(
      ImVec2(rowMin.x + rowWidth - buttons - row.padding,
             rowMin.y + ((row.height - ImGui::GetFrameHeight()) * 0.5F)));
  int chosen = 0;
  ImGui::BeginDisabled(row.missing);
  if (ImGui::Button("Open")) {
    chosen = 1;
  }
  ImGui::EndDisabled();
  ImGui::SameLine();
  if (ImGui::Button("Remove")) {
    chosen = 2;
  }
  ImGui::SetItemTooltip("Remove from this list; the project stays on disk");
  return chosen;
}

/// One recent project's row; returns 1 to open it, 2 to remove it, 0 for
/// neither. A double-click opens a project that is there.
int draw_recent_row(const RecentRow &row) noexcept {
  const ImVec2 rowMin = ImGui::GetCursorScreenPos();
  const float rowWidth = ImGui::GetContentRegionAvail().x;
  int chosen = 0;
  if (ImGui::Selectable("##project", false,
                        ImGuiSelectableFlags_AllowOverlap |
                            ImGuiSelectableFlags_AllowDoubleClick,
                        ImVec2(rowWidth, row.height)) &&
      ImGui::IsMouseDoubleClicked(ImGuiMouseButton_Left) && !row.missing) {
    chosen = 1;
  }
  row_pill(false);
  draw_project_badge(row, rowMin);
  draw_project_text(row, rowMin);
  const int action = draw_project_actions(row, rowMin, rowWidth);
  // The row's own extent, laid out again so the next row starts under it
  // rather than after the last thing drawn on it.
  ImGui::SetCursorScreenPos(rowMin);
  ImGui::Dummy(ImVec2(rowWidth, row.height));
  return (action != 0) ? action : chosen;
}

/// The recent projects, a two-line row each: the project's symbol, its
/// name and, under it, its location, or "Missing:" and the path for one
/// that is gone; Open and Remove at the row's end.
void draw_recent_rows() noexcept {
  const std::size_t count = recent_list_count(&g_recentProjects);
  if (count == 0U) {
    ImGui::TextDisabled("No recent projects. Create one, or open one from "
                        "disk.");
    return;
  }
  refresh_missing(count);
  RecentRow row{};
  row.padding = editor_px(8.0F);
  row.height = (ImGui::GetTextLineHeight() * 2.0F) +
               ImGui::GetStyle().ItemSpacing.y + (row.padding * 2.0F);
  // A copy of the path: Open or Remove below changes the list.
  char chosen[kMaxRecentPathLength] = {};
  int action = 0;
  begin_rows();
  for (std::size_t i = 0U; i < count; ++i) {
    row.path = recent_list_at(&g_recentProjects, i);
    row.missing = g_missing.missing[i];
    ImGui::PushID(static_cast<int>(i));
    const int clicked = draw_recent_row(row);
    if (clicked != 0) {
      action = clicked;
      std::snprintf(chosen, sizeof(chosen), "%s", row.path);
    }
    ImGui::PopID();
  }
  end_rows();
  if (action == 1) {
    static_cast<void>(project_hub_open(chosen));
  } else if (action == 2) {
    recent_list_remove(&g_recentProjects, chosen);
  }
}

/// The name a new project is suggested under, as Unity Hub suggests "My
/// project": "My Project", numbered past any already in the location.
void suggest_name() noexcept {
  if (g_hub.newName[0] != '\0') {
    return;
  }
  constexpr int kTries = 100;
  for (int n = 1; n <= kTries; ++n) {
    char name[sizeof(g_hub.newName)] = "My Project";
    if (n > 1) {
      std::snprintf(name, sizeof(name), "My Project %d", n);
    }
    std::error_code ec{};
    if ((g_hub.newLocation[0] == '\0') ||
        !fs::exists(fs::path(g_hub.newLocation) / name, ec)) {
      std::memcpy(g_hub.newName, name, sizeof(name));
      return;
    }
  }
}

/// Shows the New Project page, its location suggested where the last
/// project is, a name not yet taken there, and no earlier failure carried
/// onto it.
void open_new_project_page() noexcept {
  set_error("");
  suggest_location();
  suggest_name();
  g_hub.page = HubPage::NewProject;
}

/// A page's title over its one-line description.
void draw_page_title(const char *title, const char *subtitle) noexcept {
  push_title_font(1.5F);
  ImGui::TextUnformatted(title);
  pop_title_font();
  if (subtitle != nullptr) {
    ImGui::TextDisabled("%s", subtitle);
  }
  ImGui::Dummy(ImVec2(0.0F, editor_px(8.0F)));
}

/// The last open or create failure, wrapped to `width`.
void draw_hub_error(float width) noexcept {
  if (g_hub.error[0] == '\0') {
    return;
  }
  ImGui::PushStyleColor(ImGuiCol_Text, theme_tone_color(ThemeTone::Danger));
  ImGui::PushTextWrapPos(ImGui::GetCursorPosX() + width);
  ImGui::TextWrapped("%s", g_hub.error);
  ImGui::PopTextWrapPos();
  ImGui::PopStyleColor();
}

/// The Projects page: its title with Open and New Project, the accent
/// button, at its end, then the recent projects.
void draw_projects_page() noexcept {
  const float width = ImGui::GetContentRegionAvail().x;
  const ImVec2 at = ImGui::GetCursorScreenPos();
  draw_page_title("Projects", nullptr);
  const ImGuiStyle &style = ImGui::GetStyle();
  const float buttons = ImGui::CalcTextSize("New Project...").x +
                        ImGui::CalcTextSize("Open...").x +
                        (style.FramePadding.x * 4.0F) + style.ItemSpacing.x;
  const ImVec2 after = ImGui::GetCursorScreenPos();
  ImGui::SetCursorScreenPos(ImVec2(at.x + width - buttons, at.y));
  ImGui::BeginDisabled(g_hub.openDialog != core::kNoFileDialog);
  if (ImGui::Button("Open...")) {
    project_hub_request_open_dialog();
  }
  ImGui::EndDisabled();
  ImGui::SameLine();
  if (primary_button("New Project...")) {
    open_new_project_page();
  }
  ImGui::SetCursorScreenPos(after);
  draw_hub_error(width);
  ImGui::BeginChild("##recent", ImVec2(width, 0.0F), ImGuiChildFlags_None,
                    ImGuiWindowFlags_None);
  draw_recent_rows();
  ImGui::EndChild();
}

/// How many cards of at least `minimum` fit `width` with `gap` between,
/// and how wide each then is.
struct CardGrid final {
  int columns = 1;
  float cardWidth = 0.0F;
  float gap = 0.0F;
};

CardGrid card_grid(float width) noexcept {
  CardGrid grid{};
  grid.gap = editor_px(12.0F);
  const float minimum = editor_px(200.0F);
  grid.columns = std::max(1, static_cast<int>((width + grid.gap) /
                                              (minimum + grid.gap)));
  grid.cardWidth =
      (width - (grid.gap * static_cast<float>(grid.columns - 1))) /
      static_cast<float>(grid.columns);
  return grid;
}

/// Starts card `index` of a grid: beside the one before it, or on a new
/// row once the row is full.
void place_card(const CardGrid &grid, std::size_t index) noexcept {
  if ((index % static_cast<std::size_t>(grid.columns)) != 0U) {
    ImGui::SameLine(0.0F, grid.gap);
  } else if (index != 0U) {
    ImGui::Dummy(ImVec2(0.0F, grid.gap - ImGui::GetStyle().ItemSpacing.y));
  }
}

/// The templates as a grid of cards; a click chooses one, a double-click
/// creates the project from it.
void draw_template_cards() noexcept {
  const std::span<const ProjectTemplate> templates = project_templates();
  const CardGrid grid = card_grid(ImGui::GetContentRegionAvail().x);
  for (std::size_t i = 0U; i < templates.size(); ++i) {
    place_card(grid, i);
    char id[32] = {};
    std::snprintf(id, sizeof(id), "##template_%zu", i);
    const GalleryCard card{id, templates[i].name, templates[i].summary,
                           templates[i].tag, templates[i].picture,
                           i == g_hub.templateIndex};
    const CardClick click = gallery_card(card, grid.cardWidth);
    if (click != CardClick::None) {
      g_hub.templateIndex = i;
    }
    if ((click == CardClick::Activate) && (g_hub.newName[0] != '\0') &&
        (g_hub.newLocation[0] != '\0')) {
      static_cast<void>(project_hub_create(g_hub.newLocation, g_hub.newName));
    }
  }
}

/// What the chosen template puts in the project, a row each: its symbol,
/// its name and what it is.
void draw_template_items(const ProjectTemplate &chosen) noexcept {
  const float glyph = ImGui::GetFontSize();
  const float indent = glyph + editor_px(10.0F);
  for (const TemplateItem &item : chosen.items) {
    const ImVec2 at = ImGui::GetCursorScreenPos();
    draw_symbol(ImGui::GetWindowDrawList(), item.symbol,
                ImVec2(at.x, at.y + editor_px(1.0F)), glyph,
                theme_color_u32(current_theme_tokens().icon));
    ImGui::SetCursorScreenPos(ImVec2(at.x + indent, at.y));
    ImGui::BeginGroup();
    ImGui::TextUnformatted(item.title);
    ImGui::PushTextWrapPos(0.0F);
    ImGui::TextDisabled("%s", item.detail);
    ImGui::PopTextWrapPos();
    ImGui::EndGroup();
    ImGui::Dummy(ImVec2(0.0F, editor_px(4.0F)));
  }
}

/// The new project's name and location, the folder button choosing the
/// location, and where the project will be made.
void draw_new_project_fields() noexcept {
  static_cast<void>(take_dialog(&g_hub.folderDialog, g_hub.newLocation,
                                sizeof(g_hub.newLocation)));
  ImGui::TextUnformatted("Name");
  ImGui::SetNextItemWidth(-FLT_MIN);
  ImGui::InputText("##project_name", g_hub.newName, sizeof(g_hub.newName));
  ImGui::TextUnformatted("Location");
  ImGui::SetNextItemWidth(ImGui::GetContentRegionAvail().x -
                          ImGui::GetFrameHeight() -
                          ImGui::GetStyle().ItemSpacing.x);
  ImGui::InputText("##project_location", g_hub.newLocation,
                   sizeof(g_hub.newLocation));
  ImGui::SameLine();
  SymbolButton browse{};
  browse.id = "##project_browse";
  browse.symbol = Symbol::FolderOpen;
  browse.tooltip = "Choose the folder";
  browse.enabled = g_hub.folderDialog == core::kNoFileDialog;
  if (symbol_button(browse)) {
    g_hub.folderDialog = core::platform_request_file_dialog(
        core::FileDialogKind::Folder, nullptr, 0,
        (g_hub.newLocation[0] != '\0') ? g_hub.newLocation : nullptr);
  }
  if ((g_hub.newName[0] != '\0') && (g_hub.newLocation[0] != '\0')) {
    ImGui::PushTextWrapPos(0.0F);
    ImGui::TextDisabled("Creates %s/%s with a %s.project file inside.",
                        g_hub.newLocation, g_hub.newName, g_hub.newName);
    ImGui::PopTextWrapPos();
  }
}

/// Cancel and Create Project at the bottom right of the detail.
void draw_new_project_buttons(float width) noexcept {
  const ImGuiStyle &style = ImGui::GetStyle();
  const float buttons = ImGui::CalcTextSize("Cancel").x +
                        ImGui::CalcTextSize("Create Project").x +
                        (style.FramePadding.x * 4.0F) + style.ItemSpacing.x;
  ImGui::SetCursorPos(
      ImVec2(ImGui::GetCursorPosX() + width - buttons,
             std::max(ImGui::GetCursorPosY(),
                      ImGui::GetWindowHeight() - ImGui::GetFrameHeight() -
                          style.WindowPadding.y)));
  if (ImGui::Button("Cancel")) {
    set_error("");
    g_hub.page = HubPage::Projects;
  }
  ImGui::SameLine();
  ImGui::BeginDisabled((g_hub.newName[0] == '\0') ||
                       (g_hub.newLocation[0] == '\0'));
  if (primary_button("Create Project")) {
    static_cast<void>(project_hub_create(g_hub.newLocation, g_hub.newName));
  }
  ImGui::EndDisabled();
}

/// The chosen template's picture, name, description and contents, then
/// the form that creates the project from it.
void draw_template_detail() noexcept {
  const std::span<const ProjectTemplate> templates = project_templates();
  const ProjectTemplate &chosen =
      templates[std::min(g_hub.templateIndex, templates.size() - 1U)];
  const float width = ImGui::GetContentRegionAvail().x;
  const ImVec2 at = ImGui::GetCursorScreenPos();
  const float tall = width * 0.5F;
  draw_hub_picture(ImGui::GetWindowDrawList(), chosen.picture, at,
                   ImVec2(at.x + width, at.y + tall), editor_px(10.0F),
                   ImDrawFlags_RoundCornersAll);
  ImGui::Dummy(ImVec2(width, tall + editor_px(8.0F)));
  push_title_font(1.2F);
  ImGui::TextUnformatted(chosen.name);
  pop_title_font();
  ImGui::PushTextWrapPos(0.0F);
  ImGui::PushStyleColor(ImGuiCol_Text, theme_tone_color(ThemeTone::Secondary));
  ImGui::TextWrapped("%s", chosen.description);
  ImGui::PopStyleColor();
  ImGui::PopTextWrapPos();
  ImGui::Dummy(ImVec2(0.0F, editor_px(6.0F)));
  draw_template_items(chosen);
  ImGui::Separator();
  draw_new_project_fields();
  draw_hub_error(width);
  draw_new_project_buttons(width);
}

/// The New Project page: the templates as cards, and beside them the
/// chosen one's detail with the form, as Unity Hub's New project screen
/// is laid out.
void draw_new_project_page() noexcept {
  const float detail = editor_px(320.0F);
  const float gap = editor_px(24.0F);
  const float avail = ImGui::GetContentRegionAvail().x;
  ImGui::BeginChild("##templates", ImVec2(std::max(avail - detail - gap,
                                                   editor_px(200.0F)),
                                          0.0F));
  draw_page_title("New Project", "Start from a template. Everything it adds "
                                 "is ordinary project content you can "
                                 "change.");
  draw_template_cards();
  ImGui::EndChild();
  ImGui::SameLine(0.0F, gap);
  ImGui::BeginChild("##template_detail", ImVec2(0.0F, 0.0F));
  draw_template_detail();
  ImGui::EndChild();
}

/// The Samples page: each sample that came with the editor as a card,
/// opened by Open or a double-click.
void draw_samples_page() noexcept {
  if (!g_hub.samplesChecked) {
    g_hub.samplesChecked = true;
    if (!find_bundled_sample_project(g_hub.samplePath,
                                     sizeof(g_hub.samplePath))) {
      g_hub.samplePath[0] = '\0';
    }
  }
  draw_page_title("Samples", "Projects that come with the editor, ready to "
                             "open and look around in.");
  draw_hub_error(ImGui::GetContentRegionAvail().x);
  if (g_hub.samplePath[0] == '\0') {
    ImGui::TextDisabled("No samples were installed with the editor.");
    return;
  }
  const CardGrid grid = card_grid(ImGui::GetContentRegionAvail().x);
  const GalleryCard card{"##sample_island", "Island",
                         "The lit island scene, with a character, audio "
                         "and scripts.",
                         "Sample", HubPicture::Island, true};
  const CardClick click = gallery_card(card, grid.cardWidth);
  ImGui::Dummy(ImVec2(0.0F, editor_px(6.0F)));
  if (primary_button("Open Sample") || (click == CardClick::Activate)) {
    static_cast<void>(project_hub_open(g_hub.samplePath));
  }
}

/// The engine's icon beside "Engine" over "Project hub", heading the
/// sidebar.
void draw_hub_brand() noexcept {
  const float side = editor_px(28.0F);
  const ImVec2 at = ImGui::GetCursorScreenPos();
  draw_app_icon(ImGui::GetWindowDrawList(), at, side);
  ImGui::SetCursorScreenPos(ImVec2(at.x + side + editor_px(10.0F),
                                   at.y + (side * 0.5F) -
                                       ImGui::GetTextLineHeight()));
  ImGui::BeginGroup();
  push_title_font();
  ImGui::TextUnformatted("Engine");
  pop_title_font();
  ImGui::SetCursorPosY(ImGui::GetCursorPosY() - ImGui::GetStyle().ItemSpacing.y);
  ImGui::TextDisabled("Project hub");
  ImGui::EndGroup();
  ImGui::SetCursorScreenPos(ImVec2(at.x, at.y + side));
  ImGui::Dummy(ImVec2(0.0F, editor_px(16.0F)));
}

/// The sidebar: the brand, then the pages as rows, the shown one on the
/// accent pill and Projects with its count, as Unity Hub's sidebar lists
/// its sections.
void draw_hub_sidebar() noexcept {
  ImGui::PushStyleVar(ImGuiStyleVar_WindowPadding,
                      ImVec2(editor_px(14.0F), editor_px(16.0F)));
  ImGui::BeginChild("##hub_sidebar", ImVec2(editor_px(240.0F), 0.0F),
                    ImGuiChildFlags_AlwaysUseWindowPadding);
  ImGui::PopStyleVar();
  draw_hub_brand();
  char count[16] = {};
  std::snprintf(count, sizeof(count), "%zu",
                recent_list_count(&g_recentProjects));
  begin_rows();
  if (nav_row(Symbol::Folder, "Projects", g_hub.page == HubPage::Projects,
              count)) {
    g_hub.page = HubPage::Projects;
  }
  if (nav_row(Symbol::Template, "New Project",
              g_hub.page == HubPage::NewProject, nullptr) &&
      (g_hub.page != HubPage::NewProject)) {
    open_new_project_page();
  }
  if (nav_row(Symbol::Book, "Samples", g_hub.page == HubPage::Samples,
              nullptr)) {
    g_hub.page = HubPage::Samples;
  }
  end_rows();
  ImGui::EndChild();
}

/// The shown page on the raised panel beside the sidebar.
void draw_hub_page() noexcept {
  const float margin = editor_px(12.0F);
  ImGui::SetCursorPos(ImVec2(ImGui::GetCursorPosX(),
                             ImGui::GetCursorPosY() + margin));
  ImGui::PushStyleColor(ImGuiCol_ChildBg,
                        theme_color_vec4(current_theme_tokens().panel));
  ImGui::PushStyleVar(ImGuiStyleVar_ChildRounding, editor_px(12.0F));
  ImGui::PushStyleVar(ImGuiStyleVar_WindowPadding,
                      ImVec2(editor_px(24.0F), editor_px(22.0F)));
  ImGui::BeginChild("##hub_page",
                    ImVec2(-margin, ImGui::GetContentRegionAvail().y - margin),
                    ImGuiChildFlags_AlwaysUseWindowPadding);
  ImGui::PopStyleVar(2);
  ImGui::PopStyleColor();
  switch (g_hub.page) {
  case HubPage::NewProject:
    draw_new_project_page();
    break;
  case HubPage::Samples:
    draw_samples_page();
    break;
  case HubPage::Projects:
  default:
    draw_projects_page();
    break;
  }
  ImGui::EndChild();
}

} // namespace

RecentList &recent_projects() noexcept { return g_recentProjects; }

bool project_display_name(const char *path, char *out,
                          std::size_t capacity) noexcept {
  if ((out == nullptr) || (capacity == 0U)) {
    return false;
  }
  out[0] = '\0';
  if ((path == nullptr) || (path[0] == '\0')) {
    return false;
  }
  fs::path parsed(path);
  while (!parsed.empty() && !parsed.has_filename()) {
    parsed = parsed.parent_path();
  }
  const std::string name =
      (parsed.extension() == content::kProjectFileExtension)
          ? parsed.stem().string()
          : parsed.filename().string();
  if (name.empty() || (name.size() >= capacity)) {
    return false;
  }
  std::memcpy(out, name.c_str(), name.size() + 1U);
  return true;
}

namespace {

/// Reads the open project's name into the session: its document's, or its
/// file's stem when the document cannot be read.
void read_project_name() noexcept {
  char *out = editor_session().projectName;
  const std::size_t capacity = sizeof(EditorSession::projectName);
  out[0] = '\0';
  if (!has_open_project()) {
    return;
  }
  const char *file = active_config().projectFile;
  std::unique_ptr<content::ProjectDocument> document(
      new (std::nothrow) content::ProjectDocument());
  if ((document != nullptr) &&
      content::read_project_document(file, document.get()).has_value() &&
      (document->name[0] != '\0')) {
    std::snprintf(out, capacity, "%s", document->name);
    return;
  }
  static_cast<void>(project_display_name(file, out, capacity));
}

} // namespace

void project_hub_note_open_project() noexcept {
  if (has_open_project()) {
    recent_list_add(&g_recentProjects, active_config().projectFile);
  }
  read_project_name();
}

void project_hub_seed_bundled_sample() noexcept {
  if (recent_list_count(&g_recentProjects) != 0U) {
    return;
  }
  // Listed by its document, as every opened project is, so opening it
  // later finds the same entry rather than adding a second one.
  char sample[kMaxRecentPathLength] = {};
  static ProjectStorage storage{};
  EngineConfig probe{};
  if (find_bundled_sample_project(sample, sizeof(sample)) &&
      open_project(sample, &storage, &probe).has_value()) {
    recent_list_add(&g_recentProjects, storage.projectFile);
  }
}

bool project_hub_open(const char *path) noexcept {
  // Checked here, before this run ends, so a project that cannot open
  // says why in the hub instead of bouncing the editor back to it.
  static ProjectStorage storage{};
  EngineConfig probe{};
  const auto opened = open_project(path, &storage, &probe);
  if (!opened.has_value()) {
    const ProjectOpenFailure &failure = opened.error();
    char message[sizeof(g_hub.error)] = {};
    std::snprintf(message, sizeof(message), "%.500s: %s%s%s",
                  (path != nullptr) ? path : "",
                  project_open_failure_text(failure.kind),
                  (failure.detail[0] != '\0') ? ": " : "", failure.detail);
    set_error(message);
    g_hub.openErrorPending = true;
    return false;
  }
  set_error("");
  // A project chosen by its directory is listed by its document instead.
  if ((path != nullptr) && (std::strcmp(path, storage.projectFile) != 0)) {
    recent_list_remove(&g_recentProjects, path);
  }
  recent_list_add(&g_recentProjects, storage.projectFile);
  if (editor_session().playState != PlayState::Stopped) {
    stop_play_mode();
  }
  if (request_scene_project_switch(storage.projectFile)) {
    static_cast<void>(request_project_switch(storage.projectFile));
  }
  return true;
}

bool project_hub_create(const char *location, const char *name) noexcept {
  const std::span<const ProjectTemplate> templates = project_templates();
  const ProjectTemplate &chosen =
      templates[std::min(g_hub.templateIndex, templates.size() - 1U)];
  const std::string templateDir =
      (fs::path(active_config().engineRoot) / chosen.directory).string();
  char projectFile[kProjectOsPathCapacity] = {};
  const auto created = create_project(location, name, templateDir.c_str(),
                                      projectFile, sizeof(projectFile));
  if (!created.has_value()) {
    char message[256] = {};
    std::snprintf(message, sizeof(message), "The project was not created: %s.",
                  project_create_failure_text(created.error()));
    set_error(message);
    return false;
  }
  g_hub.newName[0] = '\0';
  return project_hub_open(projectFile);
}

void project_hub_request_open_dialog() noexcept {
  if (g_hub.openDialog != core::kNoFileDialog) {
    return;
  }
  static const core::FileDialogFilter kFilter{"Project", "project"};
  g_hub.openDialog = core::platform_request_file_dialog(
      core::FileDialogKind::Open, &kFilter, 1, nullptr);
}

void project_hub_poll_dialogs() noexcept {
  char opened[kMaxRecentPathLength] = {};
  if (take_dialog(&g_hub.openDialog, opened, sizeof(opened))) {
    static_cast<void>(project_hub_open(opened));
  }
}

void project_hub_close_project() noexcept {
  if (editor_session().playState != PlayState::Stopped) {
    stop_play_mode();
  }
  if (request_scene_project_switch("")) {
    static_cast<void>(request_project_switch(""));
  }
}

const char *project_hub_error() noexcept { return g_hub.error; }

bool project_hub_open_error_pending() noexcept {
  return g_hub.openErrorPending;
}

void project_hub_acknowledge_error() noexcept { set_error(""); }

void draw_project_open_error_popup() noexcept {
  constexpr const char *kPopup = "Could not open project";
  if (g_hub.openErrorPending && !ImGui::IsPopupOpen(kPopup)) {
    ImGui::OpenPopup(kPopup);
  }
  const ImGuiViewport *viewport = ImGui::GetMainViewport();
  if (viewport != nullptr) {
    ImGui::SetNextWindowSize(ImVec2(viewport->WorkSize.x * 0.5F, 0.0F),
                             ImGuiCond_Appearing);
  }
  if (!ImGui::BeginPopupModal(kPopup, nullptr,
                              ImGuiWindowFlags_AlwaysAutoResize)) {
    return;
  }
  // Forgotten elsewhere (a later open that succeeded): nothing to show.
  if (!g_hub.openErrorPending) {
    ImGui::CloseCurrentPopup();
    ImGui::EndPopup();
    return;
  }
  ImGui::TextUnformatted("The project was not opened; this one stays open.");
  ImGui::Separator();
  ImGui::TextWrapped("%s", g_hub.error);
  if (ImGui::Button("OK")) {
    project_hub_acknowledge_error();
    ImGui::CloseCurrentPopup();
  }
  ImGui::EndPopup();
}

void draw_project_hub() noexcept {
  // The window's own title bar first, when the editor draws its frame; the
  // hub fills what it leaves.
  draw_hub_title_bar();
  const ImGuiViewport *viewport = ImGui::GetMainViewport();
  if (viewport == nullptr) {
    return;
  }
  ImGui::SetNextWindowPos(viewport->WorkPos);
  ImGui::SetNextWindowSize(viewport->WorkSize);
  ImGui::SetNextWindowViewport(viewport->ID);
  constexpr ImGuiWindowFlags kFlags =
      ImGuiWindowFlags_NoDecoration | ImGuiWindowFlags_NoMove |
      ImGuiWindowFlags_NoSavedSettings | ImGuiWindowFlags_NoDocking |
      ImGuiWindowFlags_NoBringToFrontOnFocus;
  // The sidebar and the page panel lay out their own padding.
  ImGui::PushStyleVar(ImGuiStyleVar_WindowPadding, ImVec2(0.0F, 0.0F));
  // The sidebar sits on the canvas, under the page's raised panel.
  ImGui::PushStyleColor(ImGuiCol_WindowBg,
                        theme_color_vec4(current_theme_tokens().canvas));
  const bool shown = ImGui::Begin(kProjectHubWindow, nullptr, kFlags);
  ImGui::PopStyleColor();
  ImGui::PopStyleVar();
  if (shown) {
    draw_hub_sidebar();
    ImGui::SameLine(0.0F, 0.0F);
    draw_hub_page();
  }
  ImGui::End();
}

void project_hub_reset() noexcept {
  core::platform_abandon_file_dialog(g_hub.openDialog);
  core::platform_abandon_file_dialog(g_hub.folderDialog);
  g_hub = HubState{};
  g_missing = MissingCache{};
  recent_list_forget(&g_recentProjects);
}

} // namespace engine::editor
