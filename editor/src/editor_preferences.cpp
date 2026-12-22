// Implements the pages that edit the editor's preferences and the window
// that shows them (editor_preferences.h).

#include "editor_preferences.h"

#include "editor_autosave.h"
#include "editor_facet_combos.h"
#include "editor_facet_controls.h"
#include "editor_facet_menus.h"
#include "editor_facet_properties.h"
#include "editor_facet_tooltip.h"
#include "editor_inspector_widgets.h"
#include "editor_look.h"
#include "editor_panel_windows.h"
#include "editor_preference_store.h"
#include "editor_scene_query.h"
#include "editor_session.h"
#include "editor_settings_pages.h"
#include "editor_shortcuts.h"
#include "editor_theme.h"
#include "editor_window_frame.h"

#include <algorithm>
#include <cmath>
#include <cstdint>
#include <cstdio>
#include <cstring>
#include <iterator>

#include "engine/core/cvar.h"
#include "engine/core/string_util.h"
#include "imgui.h"
#include "imgui_internal.h"

namespace engine::editor {

namespace {

constexpr const char *kShowPreferencesCvar = "editor.show_preferences";

/// What the pages hold between frames.
struct PreferencesState final {
  /// The page shown, kept while the editor runs.
  std::size_t page = 0U;
  /// The font path being typed, seeded from the cvar when the pages open.
  char fontDraft[512] = {};
  bool draftSeeded = false;
  /// What the Keyboard page's list is cut down to.
  char shortcutQuery[64] = {};
  /// Why the last shortcut pressed was refused, and the action it was
  /// pressed for.
  char refusal[128] = {};
  EditorAction refused = EditorAction::Count;
};
PreferencesState g_state{};

/// The key a capture takes: the first keyboard key other than a modifier
/// pressed this frame, or ImGuiKey_None. Mouse buttons and gamepad keys
/// never bind.
ImGuiKey captured_key() noexcept {
  for (int k = ImGuiKey_NamedKey_BEGIN; k < ImGuiKey_GamepadStart; ++k) {
    const ImGuiKey key = static_cast<ImGuiKey>(k);
    const bool modifier =
        (key == ImGuiKey_LeftCtrl) || (key == ImGuiKey_RightCtrl) ||
        (key == ImGuiKey_LeftShift) || (key == ImGuiKey_RightShift) ||
        (key == ImGuiKey_LeftAlt) || (key == ImGuiKey_RightAlt) ||
        (key == ImGuiKey_LeftSuper) || (key == ImGuiKey_RightSuper);
    if (!modifier && ImGui::IsKeyPressed(key, false)) {
      return key;
    }
  }
  return ImGuiKey_None;
}

/// Binds `chord` to `action`, or keeps why it cannot be for its row.
void bind_captured_chord(EditorAction action, ImGuiKeyChord chord) noexcept {
  EditorAction conflict = EditorAction::Count;
  if (rebind_editor_action(action, chord, &conflict)) {
    ImGui::MarkIniSettingsDirty();
    return;
  }
  g_state.refused = action;
  if (conflict != EditorAction::Count) {
    // The action's name, without the "..." its menu item ends in.
    const char *label = editor_shortcut(conflict).label;
    const auto length = static_cast<int>(std::strcspn(label, "."));
    std::snprintf(g_state.refusal, sizeof(g_state.refusal),
                  "%.*s already uses that shortcut.", length, label);
  } else {
    std::snprintf(g_state.refusal, sizeof(g_state.refusal),
                  "That key cannot be a shortcut.");
  }
}

/// Ends a capture whose keys go elsewhere now, to another window or into a
/// field being typed in, or gives its action the chord just pressed. Escape
/// and a second click on the row cancel it too, so a capture never takes a
/// key meant for something else.
void take_captured_chord() noexcept {
  const EditorAction capturing = shortcut_capture_target();
  if (capturing == EditorAction::Count) {
    return;
  }
  if (!ImGui::IsWindowFocused(ImGuiFocusedFlags_RootAndChildWindows) ||
      ImGui::GetIO().WantTextInput) {
    end_shortcut_capture();
    return;
  }
  const ImGuiKey key = captured_key();
  if (key == ImGuiKey_None) {
    return;
  }
  if (key != ImGuiKey_Escape) {
    bind_captured_chord(
        capturing, static_cast<ImGuiKeyChord>(ImGui::GetIO().KeyMods) | key);
  }
  end_shortcut_capture();
}

/// One action's row: its label, and its shortcut as a field that a click
/// starts or ends a capture in, with Remove Shortcut on its context menu
/// and, under it, why the last one pressed for it was refused.
void draw_shortcut_row(const EditorShortcut &row) noexcept {
  constexpr float kFieldWidth = 180.0F;
  begin_property(row.label);
  const bool capturing = shortcut_capture_target() == row.action;
  const char *text = editor_shortcut_text(row.action);
  const bool none = !capturing && (text[0] == '\0');
  const ImVec4 ink = capturing
                         ? theme_tone_color(ThemeTone::Info)
                         : (none ? theme_tone_color(ThemeTone::Tertiary)
                                 : ImGui::GetStyleColorVec4(ImGuiCol_Text));
  ImGui::PushStyleVar(ImGuiStyleVar_ButtonTextAlign, ImVec2(0.0F, 0.5F));
  ImGui::PushStyleColor(ImGuiCol_Text, ink);
  char shown[64] = {};
  std::snprintf(shown, sizeof(shown), "%s###shortcut",
                capturing ? "Press the new keys" : (none ? "None" : text));
  const float room = ImGui::GetContentRegionAvail().x;
  const bool pressed = ImGui::Button(
      shown, ImVec2(std::min(room, editor_px(kFieldWidth)), 0.0F));
  ImGui::PopStyleColor();
  ImGui::PopStyleVar();
  show_item_tooltip("%s", capturing ? "Escape keeps the shortcut it has"
                                    : "Click, then press the new keys");
  if (pressed) {
    g_state.refused = EditorAction::Count;
    if (capturing) {
      end_shortcut_capture();
    } else {
      begin_shortcut_capture(row.action);
    }
  }
  if (begin_row_menu("binding_menu")) {
    if (menu_item(Symbol::Close, "Remove Shortcut", nullptr, false,
                  row.chord != 0) &&
        rebind_editor_action(row.action, 0, nullptr)) {
      ImGui::MarkIniSettingsDirty();
    }
    ImGui::EndPopup();
  }
  end_property();
  if (g_state.refused == row.action) {
    ImGui::TextColored(theme_tone_color(ThemeTone::Danger), "%s",
                       g_state.refusal);
  }
}

/// The group `row` is listed in, the first word of its id ("file.save"):
/// writes it with a capital into `out`.
void shortcut_group(const EditorShortcut &row, char *out,
                    std::size_t capacity) noexcept {
  const char *dot = std::strchr(row.id, '.');
  const int length = (dot != nullptr) ? static_cast<int>(dot - row.id)
                                      : static_cast<int>(std::strlen(row.id));
  std::snprintf(out, capacity, "%.*s", length, row.id);
  out[0] = core::ascii_upper(out[0]);
}

/// Whether `row`'s action or its shortcut holds what is searched for.
bool shortcut_matches(const EditorShortcut &row) noexcept {
  const char *query = g_state.shortcutQuery;
  return (query[0] == '\0') || core::contains_ignoring_case(row.label, query) ||
         core::contains_ignoring_case(editor_shortcut_text(row.action), query);
}

/// Every shortcut that matches the search, a card for each group.
void draw_shortcut_groups() noexcept {
  char group[24] = {};
  for (std::size_t i = 0U; i < editor_shortcut_count(); ++i) {
    const EditorShortcut &row = editor_shortcut_at(i);
    if (!shortcut_matches(row)) {
      continue;
    }
    char next[24] = {};
    shortcut_group(row, next, sizeof(next));
    if (std::strcmp(group, next) != 0) {
      if (group[0] != '\0') {
        end_card();
      }
      std::snprintf(group, sizeof(group), "%s", next);
      page_heading(group);
      begin_card();
    }
    draw_shortcut_row(row);
  }
  if (group[0] != '\0') {
    end_card();
  } else {
    quiet_note("No action or shortcut matches the search.");
  }
}

/// The Keyboard page: every action's shortcut, changed by clicking it and
/// pressing the new keys, under a search and the way back to the defaults.
void draw_shortcut_bindings() noexcept {
  take_captured_chord();
  constexpr const char *kRestore = "Restore Defaults";
  const ImGuiStyle &style = ImGui::GetStyle();
  const float restore =
      ImGui::CalcTextSize(kRestore).x + (style.FramePadding.x * 2.0F);
  const float room =
      ImGui::GetContentRegionAvail().x - restore - style.ItemSpacing.x;
  static_cast<void>(search_field(
      "##shortcut_search", "Search", g_state.shortcutQuery,
      sizeof(g_state.shortcutQuery), std::max(room, editor_px(80.0F))));
  ImGui::SameLine();
  if (ImGui::Button(kRestore)) {
    g_state.refused = EditorAction::Count;
    reset_editor_shortcuts();
    ImGui::MarkIniSettingsDirty();
  }
  show_item_tooltip("Puts every shortcut back to the one it came with");
  draw_shortcut_groups();
}

/// A theme as a card with a small picture of the editor in its colours,
/// outlined in the accent while it is the theme in use; true on a click.
bool theme_card(const char *label, EditorTheme theme, float width) noexcept {
  const ThemeTokens &shown = theme_tokens(theme);
  const ThemeTokens &now = current_theme_tokens();
  const float pad = editor_px(8.0F);
  const float pictureHeight = std::round((width - (pad * 2.0F)) * 0.5F);
  const float height = pad + pictureHeight + editor_px(6.0F) +
                       ImGui::GetFontSize() + pad;
  const ImVec2 min = ImGui::GetCursorScreenPos();
  const bool clicked = ImGui::InvisibleButton(label, ImVec2(width, height));
  const bool selected = current_editor_theme() == theme;
  ImDrawList *list = ImGui::GetWindowDrawList();
  const ImVec2 max(min.x + width, min.y + height);
  const float rounding = editor_px(10.0F);
  list->AddRectFilled(min, max,
                      theme_color_u32(ImGui::IsItemHovered() ? now.hover
                                                             : now.raised),
                      rounding);
  list->AddRect(min, max,
                theme_color_u32(selected ? current_accent_colors().base
                                         : now.hairline),
                rounding, 0, selected ? editor_px(2.0F) : editor_px(1.0F));
  // The picture: the canvas, the two side panels and the view between.
  const ImVec2 p(min.x + pad, min.y + pad);
  const float w = width - (pad * 2.0F);
  const float h = pictureHeight;
  const auto rect = [&](float x0, float y0, float x1, float y1, ThemeColor c,
                        float r) noexcept {
    list->AddRectFilled(ImVec2(p.x + (w * x0), p.y + (h * y0)),
                        ImVec2(p.x + (w * x1), p.y + (h * y1)),
                        theme_color_u32(c), r);
  };
  rect(0.0F, 0.0F, 1.0F, 1.0F, shown.canvas, editor_px(6.0F));
  rect(0.03F, 0.08F, 0.24F, 0.92F, shown.panel, editor_px(3.0F));
  rect(0.76F, 0.08F, 0.97F, 0.92F, shown.panel, editor_px(3.0F));
  rect(0.27F, 0.08F, 0.73F, 0.92F, accent_colors(current_editor_accent(), theme).base,
       editor_px(3.0F));
  rect(0.06F, 0.2F, 0.2F, 0.28F, shown.text, 0.0F);
  const ImVec2 text = ImGui::CalcTextSize(label);
  list->AddText(ImVec2(min.x + ((width - text.x) * 0.5F),
                       p.y + h + editor_px(6.0F)),
                theme_color_u32(now.text), label);
  ImGui::LogText(" %s", label);
  return clicked;
}

/// The accents as swatches, the one in use ringed.
void draw_accent_row(EditorTheme theme) noexcept {
  constexpr const char *kAccentLabels[kEditorAccentCount] = {"Iris", "Ocean",
                                                             "Jade", "Ember"};
  begin_property("Accent");
  const float swatch = ImGui::GetFrameHeight();
  for (std::uint8_t i = 0U; i < kEditorAccentCount; ++i) {
    const auto accent = static_cast<EditorAccent>(i);
    if (i > 0U) {
      ImGui::SameLine();
    }
    ImGui::PushID(i);
    if (ImGui::ColorButton(
            kAccentLabels[i],
            theme_color_vec4(accent_colors(accent, theme).base),
            ImGuiColorEditFlags_NoTooltip | ImGuiColorEditFlags_NoDragDrop,
            ImVec2(swatch, swatch))) {
      static_cast<void>(
          core::cvar_set_string("editor.accent", editor_accent_name(accent)));
    }
    show_item_tooltip("%s", kAccentLabels[i]);
    if (accent == current_editor_accent()) {
      // The chosen swatch carries a ring in the text colour, outside its
      // edge so the swatch itself stays the accent.
      const float ring = editor_px(2.0F);
      ImGui::GetWindowDrawList()->AddRect(
          ImVec2(ImGui::GetItemRectMin().x - ring,
                 ImGui::GetItemRectMin().y - ring),
          ImVec2(ImGui::GetItemRectMax().x + ring,
                 ImGui::GetItemRectMax().y + ring),
          ImGui::GetColorU32(ImGuiCol_Text),
          ImGui::GetStyle().FrameRounding + ring, 0, editor_px(1.5F));
    }
    ImGui::PopID();
  }
  end_property();
}

/// How large the interface is drawn, over the display's own scale. A list
/// of steps rather than a slider, whose track would move under the pointer
/// as it took effect.
void draw_interface_scale_row() noexcept {
  constexpr int kPercents[] = {75, 90, 100, 110, 125, 150, 175, 200};
  const int current = static_cast<int>(std::lround(interface_scale() * 100.0F));
  char label[16] = {};
  std::snprintf(label, sizeof(label), "%d%%", current);
  begin_property("Interface Scale");
  cap_value_width(kChoiceWidth);
  if (begin_combo(kPropertyValueId, label)) {
    for (const int percent : kPercents) {
      std::snprintf(label, sizeof(label), "%d%%", percent);
      if (choice_item(label, percent == current)) {
        set_interface_scale(static_cast<float>(percent) / 100.0F);
      }
    }
    ImGui::EndCombo();
  }
  show_item_tooltip("Size of the editor's text and controls, over the "
                    "scale the display is set to");
  end_property();
}

/// The font Chinese and Japanese text is in, and the file to use next time.
void draw_cjk_font() noexcept {
  begin_card(CardRows::Apart);
  const char *loaded = loaded_cjk_font();
  const char *name = loaded;
  for (const char *at = loaded; *at != '\0'; ++at) {
    name = ((*at == '/') || (*at == '\\')) ? (at + 1) : name;
  }
  if (loaded[0] != '\0') {
    text_row("In Use", name, loaded);
  } else {
    text_row("In Use", "None");
  }
  begin_property("Font File");
  ImGui::InputTextWithHint(kPropertyValueId, "The bundled font",
                           g_state.fontDraft, sizeof(g_state.fontDraft));
  show_item_tooltip("A .ttf, .ttc or .otf file with the characters your "
                    "project uses");
  end_property();
  begin_value_row("##font_buttons");
  if (ImGui::Button("Apply")) {
    choose_cjk_font(g_state.fontDraft);
    ImGui::MarkIniSettingsDirty();
  }
  ImGui::SameLine();
  if (ImGui::Button("Use Bundled")) {
    g_state.fontDraft[0] = '\0';
    choose_cjk_font("");
    ImGui::MarkIniSettingsDirty();
  }
  end_property();
  end_card();
  quiet_note("Used the next time the editor starts.");
}

/// The Appearance page: the theme as cards, then the window frame, the
/// accent, the interface scale and the font for the characters Inter has
/// not. All but the font set a cvar, which applies on the next frame
/// (refresh_editor_theme, refresh_editor_scale) and is kept in the layout
/// file.
void draw_appearance() noexcept {
  const EditorTheme theme = current_editor_theme();
  const float gap = editor_px(10.0F);
  const float cardWidth = std::min(
      editor_px(220.0F), (ImGui::GetContentRegionAvail().x - gap) * 0.5F);
  if (theme_card("Dark", EditorTheme::Dark, cardWidth)) {
    static_cast<void>(core::cvar_set_string(
        "editor.theme", editor_theme_name(EditorTheme::Dark)));
  }
  ImGui::SameLine(0.0F, gap);
  if (theme_card("Light", EditorTheme::Light, cardWidth)) {
    static_cast<void>(core::cvar_set_string(
        "editor.theme", editor_theme_name(EditorTheme::Light)));
  }
  ImGui::Dummy(ImVec2(0.0F, editor_px(4.0F)));
  begin_card(CardRows::Apart);
  draw_window_frame_preference();
  draw_accent_row(theme);
  draw_interface_scale_row();
  end_card();
  page_heading("Chinese and Japanese Font");
  draw_cjk_font();
}

/// The Scene page: the size of the light and camera icons, and how often an
/// unsaved scene is copied aside.
void draw_scene_page() noexcept {
  begin_card(CardRows::Apart);
  float &iconScale = editor_session().iconScale;
  if (inspector_slider_float("Icon Size", &iconScale, kMinSceneIconScale,
                             kMaxSceneIconScale, "%.2fx")) {
    // A typed number may pass the slider's ends.
    iconScale = std::clamp(iconScale, kMinSceneIconScale, kMaxSceneIconScale);
    ImGui::MarkIniSettingsDirty();
  }
  end_card();
  quiet_note("The size of the light and camera icons in the Scene view.");
  page_heading("Autosave");
  begin_card(CardRows::Apart);
  std::int32_t minutes = autosave_minutes();
  if (inspector_slider_int("Interval", &minutes, 0, kMaxAutosaveMinutes,
                           (minutes == 0) ? "Off" : "%d min")) {
    set_autosave_minutes(minutes);
    ImGui::MarkIniSettingsDirty();
  }
  end_card();
  quiet_note("How often an unsaved scene is copied to the project's data "
             "folder, never over its own file. After a crash, the next launch "
             "offers the copy.");
}

/// One page of the Preferences window.
struct PreferencesPage final {
  const char *label;
  Symbol symbol;
  void (*draw)() noexcept;
};

constexpr PreferencesPage kPages[] = {
    {"Appearance", Symbol::Paint, &draw_appearance},
    {"Scene", Symbol::Scene, &draw_scene_page},
    {"Keyboard", Symbol::Keyboard, &draw_shortcut_bindings},
};
constexpr std::size_t kPageCount = std::size(kPages);
constexpr std::size_t kKeyboardPage = 2U;

/// The pages down the left side, where a click shows one.
void draw_pages_nav() noexcept {
  begin_page_list("##preferences_pages");
  for (std::size_t i = 0U; i < kPageCount; ++i) {
    if (nav_row(kPages[i].symbol, kPages[i].label, i == g_state.page,
                nullptr)) {
      g_state.page = i;
    }
  }
  end_page_list();
}

/// The shown page. A shortcut capture never outlives the Keyboard page it
/// was started from.
void draw_current_page() noexcept {
  if (g_state.page != kKeyboardPage) {
    end_shortcut_capture();
  }
  const PreferencesPage &page = kPages[g_state.page];
  // Its own id, so each page keeps where it was scrolled to.
  char id[48] = {};
  std::snprintf(id, sizeof(id), "##preferences_page_%s", page.label);
  begin_page(id, page.label);
  page.draw();
  end_page();
}

} // namespace

void register_editor_preferences() noexcept {
  static_cast<void>(
      core::cvar_register_bool(kShowPreferencesCvar, false,
                               "Toggle the Preferences window (Edit menu)"));
  register_look_cvars();
  register_preference_store();
}

void draw_preferences_pages() noexcept {
  if (!g_state.draftSeeded) {
    std::snprintf(g_state.fontDraft, sizeof(g_state.fontDraft), "%s",
                  chosen_cjk_font());
    g_state.draftSeeded = true;
  }
  draw_pages_nav();
  draw_current_page();
}

void leave_preferences_pages() noexcept {
  g_state.draftSeeded = false;
  g_state.refused = EditorAction::Count;
  end_shortcut_capture();
}

void draw_editor_preferences_panel() noexcept {
  if (!core::cvar_get_bool(kShowPreferencesCvar, false)) {
    leave_preferences_pages();
    return;
  }
  bool open = true;
  place_window_centred(ImVec2(editor_px(760.0F), editor_px(560.0F)));
  if (ImGui::Begin("Preferences", &open)) {
    draw_preferences_pages();
  } else {
    end_shortcut_capture(); // collapsed
  }
  ImGui::End();
  if (!open) {
    static_cast<void>(core::cvar_set_bool(kShowPreferencesCvar, false));
  }
}

} // namespace engine::editor
