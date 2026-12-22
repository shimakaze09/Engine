// Implements the project hub: opening a project by its document, creating
// one from a template, and the full-viewport screen that offers them, a
// sidebar of its pages (Projects, New Project, Samples, Preferences)
// beside the page shown.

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
#include "engine/core/engine_version.h"
#include "engine/core/platform.h"
#include "engine/engine.h"
#include "engine/project.h"

#include "editor_dialog.h"
#include "editor_facet_controls.h"
#include "editor_hub_gallery.h"
#include "editor_hub_projects_page.h"
#include "editor_play_mode.h"
#include "editor_preferences.h"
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
  Preferences,
};

/// The hub's per-session state.
struct HubState final {
  char error[1024] = {};
  /// A failed open the author has not acknowledged: drawn as a modal
  /// while a project is open, where the hub and its inline error are not.
  bool openErrorPending = false;
  HubPage page = HubPage::Projects;
  ProjectsPageState projects{};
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
/// Records the last failure; "" forgets it, and any failed open with it.
void set_error(const char *text) noexcept {
  std::snprintf(g_hub.error, sizeof(g_hub.error), "%s",
                (text != nullptr) ? text : "");
  if (g_hub.error[0] == '\0') {
    g_hub.openErrorPending = false;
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

/// The directory of the sample beside the executable, looked for once a
/// session; "" when there is none.
const char *bundled_sample() noexcept {
  if (!g_hub.samplesChecked) {
    g_hub.samplesChecked = true;
    if (!find_bundled_sample_project(g_hub.samplePath,
                                     sizeof(g_hub.samplePath))) {
      g_hub.samplePath[0] = '\0';
    }
  }
  return g_hub.samplePath;
}

/// Shows the New Project page, its location suggested where the last
/// project is, a name not yet taken there, and no earlier failure carried
/// onto it.
void open_new_project_page() noexcept {
  set_error("");
  if (g_hub.newLocation[0] == '\0') {
    static_cast<void>(suggest_project_location(
        bundled_sample(), g_hub.newLocation, sizeof(g_hub.newLocation)));
  }
  suggest_name();
  g_hub.page = HubPage::NewProject;
}

/// The Projects page, and what it asked for.
void show_projects_page() noexcept {
  const ProjectsPageAnswer answer = draw_projects_page(
      &g_hub.projects, g_hub.error, g_hub.openDialog != core::kNoFileDialog);
  switch (answer.ask) {
  case ProjectsPageAsk::OpenProject:
    static_cast<void>(project_hub_open(answer.path));
    break;
  case ProjectsPageAsk::OpenFromDisk:
    project_hub_request_open_dialog();
    break;
  case ProjectsPageAsk::NewProject:
    open_new_project_page();
    break;
  case ProjectsPageAsk::Samples:
    g_hub.page = HubPage::Samples;
    break;
  case ProjectsPageAsk::None:
  default:
    break;
  }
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

/// A form field's label, nearer to its field than to what stands above it.
void form_label(const char *label) noexcept {
  const float spacing = ImGui::GetStyle().ItemSpacing.y;
  ImGui::SetCursorPosY(ImGui::GetCursorPosY() - spacing + editor_px(14.0F));
  ImGui::TextColored(theme_tone_color(ThemeTone::Secondary), "%s", label);
  ImGui::SetCursorPosY(ImGui::GetCursorPosY() - spacing + editor_px(4.0F));
}

/// The new project's name and location, the folder button choosing the
/// location, and where the project will be made.
void draw_new_project_fields() noexcept {
  static_cast<void>(take_dialog(&g_hub.folderDialog, g_hub.newLocation,
                                sizeof(g_hub.newLocation)));
  form_label("Name");
  ImGui::SetNextItemWidth(-FLT_MIN);
  ImGui::InputText("##project_name", g_hub.newName, sizeof(g_hub.newName));
  form_label("Location");
  ImGui::SetNextItemWidth(ImGui::GetContentRegionAvail().x -
                          ImGui::GetFrameHeight() -
                          ImGui::GetStyle().ItemSpacing.x);
  // A path too long for the field keeps its end in sight: the folder.
  ImGui::InputText("##project_location", g_hub.newLocation,
                   sizeof(g_hub.newLocation), ImGuiInputTextFlags_ElideLeft);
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

/// Cancel and Create Project, against the right of `width`.
void draw_new_project_buttons(float width) noexcept {
  const ImGuiStyle &style = ImGui::GetStyle();
  const float buttons = ImGui::CalcTextSize("Cancel").x +
                        ImGui::CalcTextSize("Create Project").x +
                        (style.FramePadding.x * 4.0F) + style.ItemSpacing.x;
  ImGui::SetCursorPosX(ImGui::GetCursorPosX() + width - buttons);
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
/// the fields of the project it will make.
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
}

/// The chosen template's detail, which scrolls where it does not fit, over
/// what went wrong and the buttons, which are always in sight.
void draw_template_form() noexcept {
  const float width = ImGui::GetContentRegionAvail().x;
  const float footer = hub_notice_height(g_hub.error, width) +
                       ImGui::GetFrameHeight() +
                       ImGui::GetStyle().ItemSpacing.y;
  ImGui::BeginGroup();
  ImGui::BeginChild("##template_detail", ImVec2(0.0F, -footer));
  draw_template_detail();
  ImGui::EndChild();
  draw_hub_notice(g_hub.error);
  draw_new_project_buttons(width);
  ImGui::EndGroup();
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
  draw_hub_title("New Project", "Start from a template. Everything it adds "
                                "is ordinary project content you can "
                                "change.");
  draw_template_cards();
  ImGui::EndChild();
  ImGui::SameLine(0.0F, gap);
  draw_template_form();
}

/// The Samples page: each sample that came with the editor as a card,
/// opened by Open or a double-click.
void draw_samples_page() noexcept {
  const char *sample = bundled_sample();
  draw_hub_title("Samples", "Projects that come with the editor, ready to "
                            "open and look around in.");
  draw_hub_notice(g_hub.error);
  if (sample[0] == '\0') {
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
    static_cast<void>(project_hub_open(sample));
  }
}

/// The engine's icon beside "Engine" over its version, heading the
/// sidebar.
void draw_hub_brand() noexcept {
  const float side = editor_px(36.0F);
  const ImVec2 at = ImGui::GetCursorScreenPos();
  draw_app_icon(ImGui::GetWindowDrawList(), at, side);
  const float line = ImGui::GetTextLineHeight();
  const float textX = at.x + side + editor_px(12.0F);
  const float top = at.y + ((side - (line * 2.0F) - editor_px(3.0F)) * 0.5F);
  ImGui::SetCursorScreenPos(ImVec2(textX, top));
  push_title_font();
  ImGui::TextUnformatted("Engine");
  pop_title_font();
  ImGui::SetCursorScreenPos(ImVec2(textX, top + line + editor_px(3.0F)));
  ImGui::TextDisabled("%s", core::engine_version_string());
  ImGui::SetCursorScreenPos(ImVec2(at.x, at.y + side));
  ImGui::Dummy(ImVec2(0.0F, editor_px(18.0F)));
}

/// One page's row in the sidebar; true on the click that leaves another
/// page for it.
bool page_row(Symbol symbol, const char *label, HubPage page,
              const char *trailing) noexcept {
  const bool shown = g_hub.page == page;
  return nav_row(symbol, label, shown, trailing) && !shown;
}

/// The sidebar: the brand, then the pages as rows, Projects with its
/// count, and Preferences by itself at the bottom.
void draw_hub_sidebar() noexcept {
  ImGui::PushStyleVar(ImGuiStyleVar_WindowPadding,
                      ImVec2(editor_px(14.0F), editor_px(12.0F)));
  ImGui::BeginChild("##hub_sidebar", ImVec2(editor_px(220.0F), 0.0F),
                    ImGuiChildFlags_AlwaysUseWindowPadding);
  ImGui::PopStyleVar();
  draw_hub_brand();
  char count[16] = {};
  std::snprintf(count, sizeof(count), "%zu",
                recent_list_count(&recent_projects()));
  begin_rows();
  if (page_row(Symbol::Folder, "Projects", HubPage::Projects, count)) {
    g_hub.page = HubPage::Projects;
  }
  if (page_row(Symbol::Template, "New Project", HubPage::NewProject, nullptr)) {
    open_new_project_page();
  }
  if (page_row(Symbol::Book, "Samples", HubPage::Samples, nullptr)) {
    g_hub.page = HubPage::Samples;
  }
  ImGui::SetCursorPosY(std::max(
      ImGui::GetCursorPosY(),
      ImGui::GetWindowHeight() - ImGui::GetFrameHeight() - editor_px(12.0F)));
  if (page_row(Symbol::Gear, "Preferences", HubPage::Preferences, nullptr)) {
    g_hub.page = HubPage::Preferences;
  }
  end_rows();
  ImGui::EndChild();
}

/// The shown page on the raised panel beside the sidebar.
void draw_hub_page() noexcept {
  const float margin = editor_px(12.0F);
  // Under the hub's own title bar the page starts at it; the system's
  // title bar is not part of the canvas, so the page keeps its margin.
  const float top = window_frame_custom() ? 0.0F : margin;
  ImGui::SetCursorPosY(ImGui::GetCursorPosY() + top);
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
  case HubPage::Preferences:
    draw_preferences_pages();
    break;
  case HubPage::Projects:
  default:
    show_projects_page();
    break;
  }
  ImGui::EndChild();
  if (g_hub.page != HubPage::Preferences) {
    leave_preferences_pages();
  }
}

} // namespace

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
    recent_list_add(&recent_projects(), active_config().projectFile);
  }
  read_project_name();
}

void project_hub_seed_bundled_sample() noexcept {
  if (recent_list_count(&recent_projects()) != 0U) {
    return;
  }
  // Listed by its document, as every opened project is, so opening it
  // later finds the same entry rather than adding a second one.
  char sample[kMaxRecentPathLength] = {};
  static ProjectStorage storage{};
  EngineConfig probe{};
  if (find_bundled_sample_project(sample, sizeof(sample)) &&
      open_project(sample, &storage, &probe).has_value()) {
    recent_list_add(&recent_projects(), storage.projectFile);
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
    recent_list_remove(&recent_projects(), path);
  }
  recent_list_add(&recent_projects(), storage.projectFile);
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
  Dialog dialog{};
  dialog.id = kPopup;
  dialog.title = kPopup;
  dialog.symbol = Symbol::Error;
  dialog.tone = ThemeTone::Danger;
  dialog.width = 560.0F;
  if (!begin_dialog(dialog)) {
    return;
  }
  ImGui::TextUnformatted("The project was not opened; this one stays open.");
  ImGui::TextUnformatted(g_hub.error);
  constexpr DialogButton kButtons[] = {
      {"OK", DialogButtonRole::Close, nullptr}};
  if (dialog_buttons(kButtons) != kNoDialogButton) {
    project_hub_acknowledge_error();
  }
  // Answered here, or forgotten elsewhere (a later open that succeeded).
  if (!g_hub.openErrorPending) {
    ImGui::CloseCurrentPopup();
  }
  end_dialog();
}

void draw_project_hub() noexcept {
  // The window's own title bar first, when the editor draws its frame; the
  // hub fills what it leaves.
  draw_hub_title_bar();
  const WindowRoom room = room_under_bars();
  ImGui::SetNextWindowPos(room.pos);
  ImGui::SetNextWindowSize(room.size);
  ImGui::SetNextWindowViewport(ImGui::GetMainViewport()->ID);
  constexpr ImGuiWindowFlags kFlags =
      ImGuiWindowFlags_NoDecoration | ImGuiWindowFlags_NoMove |
      ImGuiWindowFlags_NoSavedSettings | ImGuiWindowFlags_NoDocking |
      ImGuiWindowFlags_NoBringToFrontOnFocus;
  // The window is the viewport's own surface, square and unedged to its
  // corners; the sidebar and the page panel lay out their own padding.
  ImGui::PushStyleVar(ImGuiStyleVar_WindowPadding, ImVec2(0.0F, 0.0F));
  ImGui::PushStyleVar(ImGuiStyleVar_WindowRounding, 0.0F);
  ImGui::PushStyleVar(ImGuiStyleVar_WindowBorderSize, 0.0F);
  // The sidebar sits on the canvas, under the page's raised panel.
  ImGui::PushStyleColor(ImGuiCol_WindowBg,
                        theme_color_vec4(current_theme_tokens().canvas));
  const bool shown = ImGui::Begin(kProjectHubWindow, nullptr, kFlags);
  ImGui::PopStyleColor();
  ImGui::PopStyleVar(3);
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
  recent_projects_reset();
}

} // namespace engine::editor
