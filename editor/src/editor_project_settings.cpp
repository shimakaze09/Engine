// Implements the Project Settings window: the drafts its Scripting,
// Physics and Saves categories edit, the category list and the one action
// row at its foot, the checks Apply waits on, and the save that rewrites
// only the changed parts of the document, in one write, before applying
// them to the running engine.

#include "editor_project_settings.h"

#include <imgui.h>
#include <imgui_internal.h>

#include <algorithm>
#include <cmath>
#include <cstdint>
#include <cstdio>
#include <cstring>
#include <iterator>
#include <limits>
#include <memory>
#include <new>

#include "editor_facet_controls.h"
#include "editor_facet_properties.h"
#include "editor_facet_tooltip.h"
#include "editor_layer_matrix.h"
#include "editor_number_field.h"
#include "editor_panel_windows.h"
#include "editor_session.h"
#include "editor_settings_pages.h"
#include "editor_theme.h"
#include "engine/core/cvar.h"
#include "engine/core/logging.h"
#include "engine/engine.h"
#include "engine/project.h"
#include "engine/runtime/collision_layers.h"
#include "engine/runtime/save_data.h"
#include "engine/scripting/script_limits.h"
#include "engine/scripting/scripting.h"

namespace engine::editor {

namespace {

constexpr const char *kLogChannel = "editor";
constexpr const char *kShowProjectSettingsCvar = "editor.show_project_settings";
constexpr const char *kPageCvar = "editor.project_settings_page";
constexpr std::size_t kBytesPerMiB = 1024U * 1024U;

/// What the window shows, seeded from the document when it opens.
struct ProjectSettingsWindow final {
  bool seeded = false;
  /// The document the drafts were seeded from.
  char projectFile[kProjectOsPathCapacity] = {};
  char projectName[content::kProjectNameCapacity] = {};
  /// Why the document would not read; the window edits nothing then.
  bool readFailed = false;
  /// The settings the document holds, and the edits not yet applied.
  ProjectSettingsDrafts saved{};
  ProjectSettingsDrafts draft{};
  /// The outcome of the last Apply, shown until the next edit.
  char status[160] = {};
  bool statusIsError = false;
};

ProjectSettingsWindow g_window{};

bool drafts_equal(const ProjectSettingsDraft &a,
                  const ProjectSettingsDraft &b) noexcept {
  return (a.instructionLimit == b.instructionLimit) &&
         (a.memoryLimitMiB == b.memoryLimitMiB);
}

bool in_range(int value, std::uint32_t minimum, std::uint32_t maximum) noexcept {
  return (value == 0) || ((value >= static_cast<int>(minimum)) &&
                          (static_cast<std::uint32_t>(value) <= maximum));
}

bool layers_equal(const content::ProjectCollisionLayers &a,
                  const content::ProjectCollisionLayers &b) noexcept {
  for (std::size_t i = 0U; i < content::kMaxCollisionLayers; ++i) {
    if ((a.collides[i] != b.collides[i]) ||
        (std::strcmp(a.names[i], b.names[i]) != 0)) {
      return false;
    }
  }
  return true;
}

bool render_layers_equal(const content::ProjectRenderLayers &a,
                         const content::ProjectRenderLayers &b) noexcept {
  for (std::size_t i = 0U; i < content::kMaxRenderLayers; ++i) {
    if (std::strcmp(a.names[i], b.names[i]) != 0) {
      return false;
    }
  }
  return true;
}

void seed_window(const char *projectFile) noexcept {
  g_window = ProjectSettingsWindow{};
  g_window.seeded = true;
  std::snprintf(g_window.projectFile, sizeof(g_window.projectFile), "%s",
                projectFile);
  std::unique_ptr<content::ProjectDocument> document(
      new (std::nothrow) content::ProjectDocument());
  if ((document == nullptr) ||
      !content::read_project_document(projectFile, document.get())
           .has_value()) {
    g_window.readFailed = true;
    return;
  }
  std::snprintf(g_window.projectName, sizeof(g_window.projectName), "%s",
                document->name);
  g_window.saved = project_settings_drafts(*document);
  g_window.draft = g_window.saved;
}

// --- Saving ---------------------------------------------------------------

/// The parts one save writes; a null part stays as the document has it.
struct SettingsParts final {
  const ProjectSettingsDraft *scripting = nullptr;
  const content::ProjectCollisionLayers *layers = nullptr;
  const content::ProjectRenderLayers *renderLayers = nullptr;
  const int *saveMiB = nullptr;
};

/// Writes why `parts` cannot be saved into `out` and returns true, or
/// returns false when they can.
bool parts_problem(const SettingsParts &parts, char *out,
                   std::size_t capacity) noexcept {
  const char *text = nullptr;
  if (parts.scripting != nullptr) {
    text = project_settings_problem(*parts.scripting,
                                    scripting::get_memory_used());
  }
  if ((text == nullptr) && (parts.saveMiB != nullptr)) {
    text = project_saves_problem(*parts.saveMiB);
  }
  if (text != nullptr) {
    std::snprintf(out, capacity, "%s", text);
    return true;
  }
  return ((parts.layers != nullptr) &&
          project_physics_problem(*parts.layers, out, capacity)) ||
         ((parts.renderLayers != nullptr) &&
          project_rendering_problem(*parts.renderLayers, out, capacity));
}

/// Puts `draft` in `limits`, leaving unset each limit equal to the engine's
/// default, so a project that never changes one writes no "scripting"
/// section.
void stage_script_limits(content::ProjectScriptLimits &limits,
                         const ProjectSettingsDraft &draft) noexcept {
  const ProjectSettingsDraft defaults = default_project_settings_draft();
  limits.instructionLimitSet =
      draft.instructionLimit != defaults.instructionLimit;
  limits.instructionLimit =
      limits.instructionLimitSet
          ? static_cast<std::uint32_t>(draft.instructionLimit)
          : 0U;
  limits.memoryLimitSet = draft.memoryLimitMiB != defaults.memoryLimitMiB;
  limits.memoryLimitMiB = limits.memoryLimitSet
                              ? static_cast<std::uint32_t>(draft.memoryLimitMiB)
                              : 0U;
}

/// Puts a save limit of `maxSlotMiB` in `settings`, unset when it is the
/// engine's default.
void stage_save_settings(content::ProjectSaveSettings &settings,
                         int maxSlotMiB) noexcept {
  settings.maxSlotMiBSet =
      maxSlotMiB != project_saves_draft(content::ProjectSaveSettings{});
  settings.maxSlotMiB =
      settings.maxSlotMiBSet ? static_cast<std::uint32_t>(maxSlotMiB) : 0U;
}

void stage_parts(content::ProjectDocument &document,
                 const SettingsParts &parts) noexcept {
  if (parts.scripting != nullptr) {
    stage_script_limits(document.scriptLimits, *parts.scripting);
  }
  if (parts.layers != nullptr) {
    document.collisionLayers = *parts.layers;
  }
  if (parts.renderLayers != nullptr) {
    document.renderLayers = *parts.renderLayers;
  }
  if (parts.saveMiB != nullptr) {
    stage_save_settings(document.saveSettings, *parts.saveMiB);
  }
}

void apply_parts(const SettingsParts &parts, runtime::World *world) noexcept {
  if (parts.scripting != nullptr) {
    scripting::set_instruction_limit(parts.scripting->instructionLimit);
    scripting::set_memory_limit(
        static_cast<std::size_t>(parts.scripting->memoryLimitMiB) *
        kBytesPerMiB);
  }
  if (parts.layers != nullptr) {
    runtime::set_project_collision_layers(*parts.layers);
    if (world != nullptr) {
      static_cast<void>(runtime::apply_project_collision_layers(*world));
    }
  }
  if (parts.renderLayers != nullptr) {
    runtime::set_project_render_layers(*parts.renderLayers);
  }
  if (parts.saveMiB != nullptr) {
    static_cast<void>(runtime::set_save_slot_limit(
        static_cast<std::size_t>(*parts.saveMiB) * kBytesPerMiB));
  }
}

/// Checks `parts`, rewrites them into a fresh read of the document in one
/// staged write, and only then applies them; false, with the file and the
/// engine as they were, when any step fails.
bool commit_parts(const char *projectFile, const SettingsParts &parts,
                  runtime::World *world) noexcept {
  if ((projectFile == nullptr) || (projectFile[0] == '\0')) {
    return false;
  }
  char problem[160] = {};
  if (parts_problem(parts, problem, sizeof(problem))) {
    core::log_message(core::LogLevel::Error, kLogChannel, problem);
    return false;
  }
  std::unique_ptr<content::ProjectDocument> document(
      new (std::nothrow) content::ProjectDocument());
  if ((document == nullptr) ||
      !content::read_project_document(projectFile, document.get())
           .has_value()) {
    return false; // the reader logged why
  }
  stage_parts(*document, parts);
  if (!content::write_project_document(projectFile, *document)) {
    return false; // the writer logged why
  }
  apply_parts(parts, world);
  char message[400] = {};
  std::snprintf(message, sizeof(message),
                "project settings saved to %.300s and applied", projectFile);
  core::log_message(core::LogLevel::Info, kLogChannel, message);
  return true;
}

/// The parts of `drafts` that differ from `saved`.
SettingsParts changed_parts(const ProjectSettingsDrafts &drafts,
                            const ProjectSettingsDrafts &saved) noexcept {
  SettingsParts parts{};
  if (!drafts_equal(drafts.scripting, saved.scripting)) {
    parts.scripting = &drafts.scripting;
  }
  if (!layers_equal(drafts.layers, saved.layers)) {
    parts.layers = &drafts.layers;
  }
  if (!render_layers_equal(drafts.renderLayers, saved.renderLayers)) {
    parts.renderLayers = &drafts.renderLayers;
  }
  if (drafts.saveMiB != saved.saveMiB) {
    parts.saveMiB = &drafts.saveMiB;
  }
  return parts;
}

// --- Categories -----------------------------------------------------------

/// A limit's row on a card: `label`, then its number, which a drag moves by
/// a share of its size, with `tooltip` on hover.
void draw_limit_row(const char *label, int *value,
                    const char *tooltip) noexcept {
  constexpr int kMin = 0;
  constexpr int kMax = std::numeric_limits<int>::max();
  constexpr float kFieldWidth = 160.0F;
  begin_property(label);
  cap_value_width(kFieldWidth);
  NumberDrag drag{};
  drag.speed = std::max(0.1F, static_cast<float>(*value) * 0.005F);
  drag.min = &kMin;
  drag.max = &kMax;
  static_cast<void>(
      number_field(kPropertyValueId, ImGuiDataType_S32, value, drag));
  end_property();
  explain_row(tooltip);
}

void draw_scripting(bool /*alone*/) noexcept {
  ProjectSettingsDraft &draft = g_window.draft.scripting;
  begin_card(CardRows::Apart);
  draw_limit_row("Instructions per Frame", &draft.instructionLimit,
                 "Lua instructions all scripts share in one frame; a script "
                 "that runs past it stops with an error instead of freezing "
                 "the game. 0 is unlimited.");
  draw_limit_row("Memory Limit (MiB)", &draft.memoryLimitMiB,
                 "Memory the Lua scripts may hold; an allocation past it "
                 "fails with an error. 0 is unlimited.");
  end_card();
  char note[96] = {};
  std::snprintf(note, sizeof(note),
                "0 means unlimited. Scripts hold %.2f MiB now.",
                static_cast<double>(scripting::get_memory_used()) /
                    static_cast<double>(kBytesPerMiB));
  quiet_note(note);
}

/// One layer's row: its bit's number, to the right of a column `digits`
/// wide, and its name to the end of a row `width` wide.
void draw_layer_name(char (&name)[content::kCollisionLayerNameCapacity],
                     std::uint32_t bit, float digits, float width) noexcept {
  char number[8] = {};
  std::snprintf(number, sizeof(number), "%u", bit);
  const float gap = ImGui::GetStyle().ItemSpacing.x;
  const float left = ImGui::GetCursorPosX();
  ImGui::SetCursorPosX(left + digits - ImGui::CalcTextSize(number).x);
  ImGui::AlignTextToFramePadding();
  ImGui::PushStyleColor(ImGuiCol_Text, theme_tone_color(ThemeTone::Secondary));
  ImGui::TextUnformatted(number);
  ImGui::PopStyleColor();
  ImGui::SameLine(0.0F, 0.0F);
  ImGui::SetCursorPosX(left + digits + gap);
  ImGui::SetNextItemWidth(width - digits - gap);
  ImGui::InputTextWithHint("##name", "Unnamed", name, sizeof(name));
}

/// The 32 layer names of `names` on a card, in two columns read down one
/// after the other, under `note`.
void draw_layer_names(char (&names)[32][content::kCollisionLayerNameCapacity],
                      const char *note) noexcept {
  constexpr std::uint32_t kPerColumn = 16U;
  quiet_note(note);
  begin_card();
  const float gap = editor_px(16.0F);
  const float width =
      std::floor((ImGui::GetContentRegionAvail().x - gap) * 0.5F);
  const float digits = ImGui::CalcTextSize("00").x;
  const ImVec2 close(ImGui::GetStyle().ItemSpacing.x, editor_px(3.0F));
  for (std::uint32_t first = 0U; first < 32U; first += kPerColumn) {
    if (first != 0U) {
      ImGui::SameLine(0.0F, gap);
    }
    ImGui::BeginGroup();
    ImGui::PushStyleVar(ImGuiStyleVar_ItemSpacing, close);
    for (std::uint32_t bit = first; bit < (first + kPerColumn); ++bit) {
      ImGui::PushID(static_cast<int>(bit));
      draw_layer_name(names[bit], bit, digits, width);
      ImGui::PopID();
    }
    ImGui::PopStyleVar();
    ImGui::EndGroup();
  }
  end_card();
}

void draw_physics(bool alone) noexcept {
  content::ProjectCollisionLayers &layers = g_window.draft.layers;
  if (section_header("Layer Names", Symbol::Tag, alone)) {
    draw_layer_names(layers.names,
                     "What the 32 collision layers are called. A scene keeps "
                     "its layers whatever their names.");
  }
  if (section_header("Layer Collision Matrix", Symbol::Grid, alone)) {
    draw_layer_matrix(layers);
  }
}

void draw_rendering(bool alone) noexcept {
  if (section_header("Render Layer Names", Symbol::Tag, alone)) {
    draw_layer_names(g_window.draft.renderLayers.names,
                     "What the 32 layers that meshes are on, and culling "
                     "masks pick, are called. A scene keeps its layers "
                     "whatever their names.");
  }
}

void draw_saves(bool /*alone*/) noexcept {
  begin_card(CardRows::Apart);
  draw_limit_row("Largest Save (MiB)", &g_window.draft.saveMiB,
                 "The largest save slot engine.save_data writes; a larger "
                 "save is refused and the previous one kept. Saves written "
                 "before a lower limit still load.");
  end_card();
}

bool scripting_changed() noexcept {
  return !drafts_equal(g_window.draft.scripting, g_window.saved.scripting);
}
bool physics_changed() noexcept {
  return !layers_equal(g_window.draft.layers, g_window.saved.layers);
}
bool rendering_changed() noexcept {
  return !render_layers_equal(g_window.draft.renderLayers,
                              g_window.saved.renderLayers);
}
bool saves_changed() noexcept {
  return g_window.draft.saveMiB != g_window.saved.saveMiB;
}

void restore_scripting() noexcept {
  g_window.draft.scripting = default_project_settings_draft();
}
void restore_physics() noexcept {
  g_window.draft.layers = content::ProjectCollisionLayers{};
}
void restore_rendering() noexcept {
  g_window.draft.renderLayers = content::ProjectRenderLayers{};
}
void restore_saves() noexcept {
  g_window.draft.saveMiB = project_saves_draft(content::ProjectSaveSettings{});
}

/// One category of the window: its row in the list, the page it draws,
/// whether its draft differs from the document, and its defaults. A page
/// drawn `alone` opens its sections, which wait closed under All.
struct SettingsCategory final {
  const char *label;
  const char *page; // the editor.project_settings_page value
  Symbol symbol;
  void (*draw)(bool alone) noexcept;
  bool (*changed)() noexcept;
  void (*restore)() noexcept;
};

/// By name, as every settings window lists its pages.
constexpr SettingsCategory kCategories[] = {
    {"Physics", "physics", Symbol::Physics, &draw_physics, &physics_changed,
     &restore_physics},
    {"Rendering", "rendering", Symbol::Eye, &draw_rendering, &rendering_changed,
     &restore_rendering},
    {"Saves", "saves", Symbol::Save, &draw_saves, &saves_changed,
     &restore_saves},
    {"Scripting", "scripting", Symbol::Script, &draw_scripting,
     &scripting_changed, &restore_scripting},
};
constexpr std::size_t kCategoryCount = std::size(kCategories);
/// The page index of All, past the categories.
constexpr std::size_t kAllPage = kCategoryCount;

/// The page the cvar names; All for "all" or anything it does not name.
std::size_t shown_page() noexcept {
  const char *page = core::cvar_get_string(kPageCvar, "all");
  for (std::size_t i = 0U; i < kCategoryCount; ++i) {
    if (std::strcmp(page, kCategories[i].page) == 0) {
      return i;
    }
  }
  return kAllPage;
}

bool any_changed() noexcept {
  return std::any_of(
      std::begin(kCategories), std::end(kCategories),
      [](const SettingsCategory &c) noexcept { return c.changed(); });
}

/// The categories down the window's left side under All, each with
/// unapplied edits marked, as the Preferences window lists its pages.
void draw_category_list(std::size_t shown) noexcept {
  begin_page_list("##settings_categories");
  if (nav_row(Symbol::Gear, "All", shown == kAllPage,
              any_changed() ? "*" : nullptr)) {
    static_cast<void>(core::cvar_set_string(kPageCvar, "all"));
  }
  for (std::size_t i = 0U; i < kCategoryCount; ++i) {
    const SettingsCategory &category = kCategories[i];
    if (nav_row(category.symbol, category.label, shown == i,
                category.changed() ? "*" : nullptr)) {
      static_cast<void>(core::cvar_set_string(kPageCvar, category.page));
    }
  }
  end_page_list();
}

/// The shown page: on All, every category under its own header with its
/// settings indented beneath it; otherwise the one category under its
/// title.
void draw_page(std::size_t shown) noexcept {
  if (shown == kAllPage) {
    begin_page("##settings_page_all", nullptr);
    const float indent = editor_px(14.0F);
    for (const SettingsCategory &category : kCategories) {
      ImGui::PushID(category.page);
      if (section_header(category.label, category.symbol)) {
        ImGui::Indent(indent);
        category.draw(false);
        ImGui::Unindent(indent);
      }
      ImGui::PopID();
    }
    end_page();
    return;
  }
  const SettingsCategory &category = kCategories[shown];
  // Its own id, so each page keeps where it was scrolled to.
  char id[48] = {};
  std::snprintf(id, sizeof(id), "##settings_page_%s", category.page);
  begin_page(id, category.label);
  category.draw(true);
  end_page();
}

/// Writes the first changed category's problem into `out`, after the
/// category's name, and returns true; false when nothing blocks Apply.
bool changed_problem(char *out, std::size_t capacity) noexcept {
  const SettingsParts parts = changed_parts(g_window.draft, g_window.saved);
  char physics[160] = {};
  const char *text = nullptr;
  const char *category = nullptr;
  if (parts.scripting != nullptr) {
    text = project_settings_problem(*parts.scripting,
                                    scripting::get_memory_used());
    category = "Scripting";
  }
  if ((text == nullptr) && (parts.layers != nullptr) &&
      project_physics_problem(*parts.layers, physics, sizeof(physics))) {
    text = physics;
    category = "Physics";
  }
  if ((text == nullptr) && (parts.renderLayers != nullptr) &&
      project_rendering_problem(*parts.renderLayers, physics,
                                sizeof(physics))) {
    text = physics;
    category = "Rendering";
  }
  if ((text == nullptr) && (parts.saveMiB != nullptr)) {
    text = project_saves_problem(*parts.saveMiB);
    category = "Saves";
  }
  if (text == nullptr) {
    return false;
  }
  std::snprintf(out, capacity, "%s: %s", category, text);
  return true;
}

/// Lists the categories waiting on Apply into `out`.
void list_changed(char *out, std::size_t capacity) noexcept {
  std::size_t used = 0U;
  const char *separator = "Not applied yet: ";
  for (const SettingsCategory &category : kCategories) {
    if (category.changed() && (used < capacity)) {
      const int wrote = std::snprintf(out + used, capacity - used, "%s%s",
                                      separator, category.label);
      used += (wrote > 0) ? static_cast<std::size_t>(wrote) : 0U;
      separator = ", ";
    }
  }
}

/// The line above the action row: what blocks Apply, else a failed
/// Apply's outcome, else which categories wait on Apply, else how the last
/// Apply went. Returns whether a problem blocks Apply.
bool footer_status(char *out, std::size_t capacity, ThemeTone *tone) noexcept {
  out[0] = '\0';
  *tone = ThemeTone::Danger;
  if (changed_problem(out, capacity)) {
    return true;
  }
  if (g_window.statusIsError || !any_changed()) {
    std::snprintf(out, capacity, "%s", g_window.status);
    *tone = g_window.statusIsError ? ThemeTone::Danger : ThemeTone::Secondary;
    return false;
  }
  list_changed(out, capacity);
  *tone = ThemeTone::Secondary;
  return false;
}

/// What the action row asked for.
enum class SettingsAction : std::uint8_t {
  None,
  Apply,
  Revert,
  Restore,
};

/// Whose settings these are, at the start of the action row and cut before
/// `width` pixels, with the file Apply writes on hover.
void draw_project_name(float width) noexcept {
  char text[content::kProjectNameCapacity + 16U] = {};
  std::snprintf(text, sizeof(text), "Project: %s", g_window.projectName);
  const ImVec2 at = ImGui::GetCursorScreenPos();
  const float height = ImGui::GetFrameHeight();
  const ImVec2 size = ImGui::CalcTextSize(text);
  const float y = at.y + ((height - size.y) * 0.5F);
  ImGui::Dummy(
      ImVec2(std::max(editor_px(1.0F), std::min(width, size.x)), height));
  show_item_tooltip("Saved in %s, for everyone who opens the project",
                    g_window.projectFile);
  static_cast<void>(draw_cut_text(text, nullptr, ImVec2(at.x, y), at.x + width,
                                  theme_tone_color(ThemeTone::Secondary)));
}

/// The project's name, then, against the window's right edge, Restore
/// Defaults, Revert while anything differs from the document, and Apply,
/// in the accent, while it differs and nothing blocks it.
SettingsAction draw_actions(bool changed, bool valid) noexcept {
  const ImGuiStyle &style = ImGui::GetStyle();
  const float buttons =
      ImGui::CalcTextSize("Restore Defaults").x +
      ImGui::CalcTextSize("Revert").x + ImGui::CalcTextSize("Apply").x +
      (style.FramePadding.x * 6.0F) + (style.ItemSpacing.x * 2.0F);
  const float left = ImGui::GetCursorPosX();
  const float room = std::max(0.0F, ImGui::GetContentRegionAvail().x - buttons);
  draw_project_name(room - editor_px(16.0F));
  ImGui::SameLine(0.0F, 0.0F);
  ImGui::SetCursorPosX(left + room);
  SettingsAction action = SettingsAction::None;
  if (ImGui::Button("Restore Defaults")) {
    action = SettingsAction::Restore;
  }
  show_item_tooltip("Puts the shown settings back to the engine's "
                    "defaults; Apply saves them.");
  ImGui::SameLine();
  ImGui::BeginDisabled(!changed);
  if (ImGui::Button("Revert")) {
    action = SettingsAction::Revert;
  }
  ImGui::EndDisabled();
  show_item_tooltip("Puts back what the project has saved");
  ImGui::SameLine();
  ImGui::BeginDisabled(!changed || !valid);
  if (primary_button("Apply")) {
    action = SettingsAction::Apply;
  }
  ImGui::EndDisabled();
  show_item_tooltip("Saves the changes to the project and uses them now");
  return action;
}

void apply_drafts() noexcept {
  const bool saved =
      save_project_settings_drafts(g_window.projectFile, g_window.draft,
                                   g_window.saved, editor_session().world);
  if (saved) {
    g_window.saved = g_window.draft;
  }
  std::snprintf(g_window.status, sizeof(g_window.status), "%s",
                saved ? "Saved to the project and applied."
                      : "Not saved; the Log says why.");
  g_window.statusIsError = !saved;
}

void restore_shown(std::size_t shown) noexcept {
  for (std::size_t i = 0U; i < kCategoryCount; ++i) {
    if ((shown == kAllPage) || (shown == i)) {
      kCategories[i].restore();
    }
  }
}

/// The status line and the one action row, below a hairline.
void draw_footer(std::size_t shown, const char *status, ThemeTone tone,
                 bool blocked) noexcept {
  ImGui::Separator();
  if (status[0] != '\0') {
    ImGui::PushStyleColor(ImGuiCol_Text, theme_tone_color(tone));
    ImGui::TextWrapped("%s", status);
    ImGui::PopStyleColor();
  }
  switch (draw_actions(any_changed(), !blocked)) {
  case SettingsAction::Apply:
    apply_drafts();
    break;
  case SettingsAction::Revert:
    g_window.draft = g_window.saved;
    g_window.status[0] = '\0';
    g_window.statusIsError = false;
    break;
  case SettingsAction::Restore:
    restore_shown(shown);
    g_window.status[0] = '\0';
    g_window.statusIsError = false;
    break;
  case SettingsAction::None:
    break;
  }
}

/// The height the footer takes for `status`, so the pages above stop
/// short of it.
float footer_height(const char *status) noexcept {
  const ImGuiStyle &style = ImGui::GetStyle();
  float height = ImGui::GetFrameHeight() + (style.ItemSpacing.y * 2.0F) +
                 style.WindowPadding.y;
  if (status[0] != '\0') {
    height += ImGui::CalcTextSize(status, nullptr, false,
                                  ImGui::GetContentRegionAvail().x)
                  .y +
              style.ItemSpacing.y;
  }
  return height;
}

void draw_settings() noexcept {
  const std::size_t shown = shown_page();
  char status[200] = {};
  ThemeTone tone = ThemeTone::Secondary;
  const bool blocked = footer_status(status, sizeof(status), &tone);
  ImGui::BeginChild("##settings_body", ImVec2(0.0F, -footer_height(status)));
  draw_category_list(shown);
  draw_page(shown);
  ImGui::EndChild();
  draw_footer(shown, status, tone, blocked);
}

} // namespace

namespace {

/// Writes `error`, a refused layer name under `section` ("physics" or
/// "rendering"), into `out` as the window numbers layers: by bit. False
/// when the field names no layer.
bool describe_layer_name_problem(const content::ProjectReadFailure &error,
                                 const char *section, char *out,
                                 std::size_t capacity) noexcept {
  char prefix[24] = {};
  std::snprintf(prefix, sizeof(prefix), "%s.layers[", section);
  const std::size_t prefixLength = std::strlen(prefix);
  if (std::strncmp(error.field, prefix, prefixLength) != 0) {
    return false;
  }
  const char *digits = error.field + prefixLength;
  const char *close = std::strchr(digits, ']');
  const int length = (close != nullptr) ? static_cast<int>(close - digits) : 0;
  std::snprintf(out, capacity, "Layer %.*s's name %s.", length, digits,
                error.reason);
  return true;
}

} // namespace

bool project_physics_problem(const content::ProjectCollisionLayers &layers,
                             char *out, std::size_t capacity) noexcept {
  const auto valid = content::validate_collision_layers(layers);
  if (valid.has_value()) {
    return false;
  }
  if ((out != nullptr) && (capacity > 0U) &&
      !describe_layer_name_problem(valid.error(), "physics", out, capacity)) {
    std::snprintf(out, capacity, "The collision matrix %s.",
                  valid.error().reason);
  }
  return true;
}

bool project_rendering_problem(const content::ProjectRenderLayers &layers,
                               char *out, std::size_t capacity) noexcept {
  const auto valid = content::validate_render_layers(layers);
  if (valid.has_value()) {
    return false;
  }
  if ((out != nullptr) && (capacity > 0U)) {
    static_cast<void>(
        describe_layer_name_problem(valid.error(), "rendering", out, capacity));
  }
  return true;
}

bool save_project_physics(const char *projectFile,
                          const content::ProjectCollisionLayers &layers,
                          runtime::World *world) noexcept {
  SettingsParts parts{};
  parts.layers = &layers;
  return commit_parts(projectFile, parts, world);
}

ProjectSettingsDraft
project_settings_draft(const content::ProjectScriptLimits &limits) noexcept {
  const ScriptLimits inForce = project_script_limits(limits);
  ProjectSettingsDraft draft{};
  draft.instructionLimit = inForce.instructionLimit;
  draft.memoryLimitMiB = static_cast<int>(inForce.memoryLimitBytes / kBytesPerMiB);
  return draft;
}

ProjectSettingsDraft default_project_settings_draft() noexcept {
  return project_settings_draft(content::ProjectScriptLimits{});
}

const char *project_settings_problem(const ProjectSettingsDraft &draft,
                                     std::size_t memoryUsed) noexcept {
  if (!in_range(draft.instructionLimit, content::kProjectMinInstructionLimit,
                content::kProjectMaxInstructionLimit)) {
    return "Instructions per frame must be 0 (unlimited) or from 100,000 to "
           "1,000,000,000.";
  }
  if (!in_range(draft.memoryLimitMiB, content::kProjectMinMemoryLimitMiB,
                content::kProjectMaxMemoryLimitMiB)) {
    return "The memory limit must be 0 (unlimited) or from 16 to 2048 MiB.";
  }
  if ((draft.memoryLimitMiB != 0) &&
      (static_cast<std::size_t>(draft.memoryLimitMiB) * kBytesPerMiB <=
       memoryUsed)) {
    return "The running scripts already hold more memory than that.";
  }
  return nullptr;
}

bool save_project_settings(const char *projectFile,
                           const ProjectSettingsDraft &draft) noexcept {
  SettingsParts parts{};
  parts.scripting = &draft;
  return commit_parts(projectFile, parts, nullptr);
}

const char *project_saves_problem(int maxSlotMiB) noexcept {
  if ((maxSlotMiB < static_cast<int>(content::kProjectMinSaveSlotMiB)) ||
      (maxSlotMiB > static_cast<int>(content::kProjectMaxSaveSlotMiB))) {
    return "The largest save must be from 1 to 256 MiB.";
  }
  return nullptr;
}

int project_saves_draft(const content::ProjectSaveSettings &settings) noexcept {
  return settings.maxSlotMiBSet
             ? static_cast<int>(settings.maxSlotMiB)
             : static_cast<int>(runtime::kDefaultSaveSlotLimitBytes /
                                kBytesPerMiB);
}

bool save_project_saves(const char *projectFile, int maxSlotMiB) noexcept {
  SettingsParts parts{};
  parts.saveMiB = &maxSlotMiB;
  return commit_parts(projectFile, parts, nullptr);
}

ProjectSettingsDrafts
project_settings_drafts(const content::ProjectDocument &document) noexcept {
  ProjectSettingsDrafts drafts{};
  drafts.scripting = project_settings_draft(document.scriptLimits);
  drafts.layers = document.collisionLayers;
  drafts.renderLayers = document.renderLayers;
  drafts.saveMiB = project_saves_draft(document.saveSettings);
  return drafts;
}

bool save_project_settings_drafts(const char *projectFile,
                                  const ProjectSettingsDrafts &drafts,
                                  const ProjectSettingsDrafts &saved,
                                  runtime::World *world) noexcept {
  const SettingsParts parts = changed_parts(drafts, saved);
  if ((parts.scripting == nullptr) && (parts.layers == nullptr) &&
      (parts.renderLayers == nullptr) && (parts.saveMiB == nullptr)) {
    return true;
  }
  return commit_parts(projectFile, parts, world);
}

void register_project_settings() noexcept {
  static_cast<void>(core::cvar_register_bool(
      kShowProjectSettingsCvar, false,
      "Toggle the Project Settings window (Edit menu)"));
  static_cast<void>(core::cvar_register_string(
      kPageCvar, "all",
      "Project Settings category shown: all, scripting, physics, rendering "
      "or saves"));
}

void draw_project_settings_panel() noexcept {
  if (!core::cvar_get_bool(kShowProjectSettingsCvar, false) ||
      !has_open_project()) {
    g_window.seeded = false;
    return;
  }
  draw_project_settings_window(active_config().projectFile);
}

void draw_project_settings_window(const char *projectFile) noexcept {
  if (projectFile == nullptr) {
    return;
  }
  if (!g_window.seeded ||
      (std::strcmp(g_window.projectFile, projectFile) != 0)) {
    seed_window(projectFile);
  }
  bool open = true;
  place_window_centred(ImVec2(editor_px(760.0F), editor_px(560.0F)));
  if (ImGui::Begin("Project Settings", &open)) {
    if (g_window.readFailed) {
      ImGui::TextColored(theme_tone_color(ThemeTone::Danger),
                         "The project document will not read; the Log says "
                         "why.");
      ImGui::TextWrapped("%s", g_window.projectFile);
    } else {
      draw_settings();
    }
  }
  ImGui::End();
  if (!open) {
    static_cast<void>(core::cvar_set_bool(kShowProjectSettingsCvar, false));
    g_window.seeded = false;
  }
}

} // namespace engine::editor
