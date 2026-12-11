// Implements the project hub: the recent-projects list, opening a
// project by its document, creating one from the empty-project template,
// and the full-viewport screen that offers them.

#include "editor_project_hub.h"

#if defined(__clang__) && (defined(__x86_64__) || defined(__i386__)) &&        \
    !defined(__PRFCHWINTRIN_H)
#define __PRFCHWINTRIN_H // NOLINT(bugprone-reserved-identifier)
#endif

#include "imgui.h"

#include <algorithm>
#include <cstdio>
#include <cstring>
#include <filesystem>
#include <string>
#include <system_error>

#include "engine/content/project_document.h"
#include "engine/core/platform.h"
#include "engine/engine.h"
#include "engine/project.h"

#include "editor_facet_controls.h"
#include "editor_play_mode.h"
#include "editor_scene_document.h"
#include "editor_session.h"
#include "editor_theme.h"
#include "editor_window_frame.h"

namespace engine::editor {

namespace {

namespace fs = std::filesystem;

constexpr const char *kNewProjectPopup = "New Project";
/// The engine content's empty-project template, under the engine root.
constexpr const char *kEmptyProjectTemplate = "templates~/empty_project";

/// The hub's per-session state.
struct HubState final {
  char error[1024] = {};
  /// A failed open the author has not acknowledged: drawn as a modal
  /// while a project is open, where the hub and its inline error are not.
  bool openErrorPending = false;
  char newName[content::kProjectNameCapacity] = {};
  char newLocation[kProjectOsPathCapacity] = {};
  bool openNewProjectPopup = false;
  core::FileDialogTicket openDialog = core::kNoFileDialog;
  core::FileDialogTicket folderDialog = core::kNoFileDialog;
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

void draw_new_project_popup() noexcept {
  if (g_hub.openNewProjectPopup) {
    ImGui::OpenPopup(kNewProjectPopup);
    g_hub.openNewProjectPopup = false;
  }
  if (!ImGui::BeginPopupModal(kNewProjectPopup, nullptr,
                              ImGuiWindowFlags_AlwaysAutoResize)) {
    return;
  }
  static_cast<void>(take_dialog(&g_hub.folderDialog, g_hub.newLocation,
                                sizeof(g_hub.newLocation)));
  const float fieldWidth = ImGui::GetFontSize() * 34.0F;
  ImGui::TextUnformatted("Template: Empty 3D (camera, light, main script)");
  ImGui::Dummy(ImVec2(fieldWidth, editor_px(4.0F)));
  begin_property("Name");
  ImGui::InputText(kPropertyValueId, g_hub.newName, sizeof(g_hub.newName));
  end_property();
  const float browse = ImGui::CalcTextSize("Browse...").x +
                       (ImGui::GetStyle().FramePadding.x * 2.0F) +
                       ImGui::GetStyle().ItemSpacing.x;
  begin_property("Location");
  ImGui::SetNextItemWidth(ImGui::GetContentRegionAvail().x - browse);
  ImGui::InputText(kPropertyValueId, g_hub.newLocation,
                   sizeof(g_hub.newLocation));
  end_property();
  ImGui::SameLine();
  ImGui::BeginDisabled(g_hub.folderDialog != core::kNoFileDialog);
  if (ImGui::Button("Browse...")) {
    g_hub.folderDialog = core::platform_request_file_dialog(
        core::FileDialogKind::Folder, nullptr, 0,
        (g_hub.newLocation[0] != '\0') ? g_hub.newLocation : nullptr);
  }
  ImGui::EndDisabled();
  if ((g_hub.newName[0] != '\0') && (g_hub.newLocation[0] != '\0')) {
    ImGui::TextDisabled("Creates %s/%s", g_hub.newLocation, g_hub.newName);
  }
  if (g_hub.error[0] != '\0') {
    ImGui::PushStyleColor(ImGuiCol_Text, theme_tone_color(ThemeTone::Danger));
    ImGui::TextWrapped("%s", g_hub.error);
    ImGui::PopStyleColor();
  }
  ImGui::Separator();
  ImGui::BeginDisabled((g_hub.newName[0] == '\0') ||
                       (g_hub.newLocation[0] == '\0'));
  if (primary_button("Create")) {
    if (project_hub_create(g_hub.newLocation, g_hub.newName)) {
      ImGui::CloseCurrentPopup();
    }
  }
  ImGui::EndDisabled();
  ImGui::SameLine();
  if (ImGui::Button("Cancel")) {
    set_error("");
    ImGui::CloseCurrentPopup();
  }
  ImGui::EndPopup();
}

/// The hub's header across `width`: the Facet mark and Projects, then
/// Open and New Project, the accent button, at its end.
void draw_hub_header(float width) noexcept {
  const float markSide = editor_px(32.0F);
  const ImVec2 markAt = ImGui::GetCursorScreenPos();
  draw_facet_mark(ImGui::GetWindowDrawList(), markAt, markSide);
  ImGui::Dummy(ImVec2(markSide, markSide));
  ImGui::SameLine(0.0F, editor_px(12.0F));
  push_title_font(1.5F);
  ImGui::SetCursorPosY(ImGui::GetCursorPosY() +
                       ((markSide - ImGui::GetTextLineHeight()) * 0.5F));
  ImGui::TextUnformatted("Projects");
  pop_title_font();
  const ImGuiStyle &style = ImGui::GetStyle();
  const float buttons = ImGui::CalcTextSize("New Project...").x +
                        ImGui::CalcTextSize("Open...").x +
                        (style.FramePadding.x * 4.0F) + style.ItemSpacing.x;
  ImGui::SetCursorScreenPos(
      ImVec2(markAt.x + width - buttons,
             markAt.y + ((markSide - ImGui::GetFrameHeight()) * 0.5F)));
  ImGui::BeginDisabled(g_hub.openDialog != core::kNoFileDialog);
  if (ImGui::Button("Open...")) {
    project_hub_request_open_dialog();
  }
  ImGui::EndDisabled();
  ImGui::SameLine();
  if (primary_button("New Project...")) {
    set_error("");
    suggest_location();
    g_hub.openNewProjectPopup = true;
  }
  ImGui::SetCursorScreenPos(ImVec2(markAt.x, markAt.y + markSide));
  ImGui::Dummy(ImVec2(width, editor_px(16.0F)));
}

/// The last open or create failure, wrapped to `width`, while the New
/// Project form is not showing it.
void draw_hub_error(float width) noexcept {
  if ((g_hub.error[0] == '\0') || ImGui::IsPopupOpen(kNewProjectPopup)) {
    return;
  }
  ImGui::PushStyleColor(ImGuiCol_Text, theme_tone_color(ThemeTone::Danger));
  ImGui::PushTextWrapPos(ImGui::GetCursorPosX() + width);
  ImGui::TextWrapped("%s", g_hub.error);
  ImGui::PopTextWrapPos();
  ImGui::PopStyleColor();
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

void project_hub_note_open_project() noexcept {
  if (has_open_project()) {
    recent_list_add(&g_recentProjects, active_config().projectFile);
  }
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
  const std::string templateDir =
      (fs::path(active_config().engineRoot) / kEmptyProjectTemplate).string();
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
  // Room around the content, as a launcher screen has, rather than a
  // panel's tight padding.
  ImGui::PushStyleVar(ImGuiStyleVar_WindowPadding,
                      ImVec2(editor_px(40.0F), editor_px(32.0F)));
  const bool shown = ImGui::Begin(kProjectHubWindow, nullptr, kFlags);
  ImGui::PopStyleVar();
  if (shown) {
    // The content keeps a readable width, centred on a wide screen.
    const float maxWidth = editor_px(880.0F);
    const float avail = ImGui::GetContentRegionAvail().x;
    if (avail > maxWidth) {
      ImGui::SetCursorPosX(ImGui::GetCursorPosX() + ((avail - maxWidth) * 0.5F));
    }
    const float width = std::min(avail, maxWidth);
    ImGui::BeginGroup();
    draw_hub_header(width);
    draw_hub_error(width);
    ImGui::TextDisabled("Recent");
    ImGui::BeginChild("##recent", ImVec2(width, 0.0F), ImGuiChildFlags_None,
                      ImGuiWindowFlags_None);
    draw_recent_rows();
    ImGui::EndChild();
    ImGui::EndGroup();
    draw_new_project_popup();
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
