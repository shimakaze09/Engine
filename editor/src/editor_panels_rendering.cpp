// Implements the editor's Rendering panel: one property row per entry of
// the renderer's settings table, each section on a card under its header,
// reading and writing the cvar the entry names, so a setting the renderer
// adds appears here with no editor change.

#include "editor_panels_rendering.h"

#include "editor_facet_controls.h"
#include "editor_facet_properties.h"
#include "editor_inspector_widgets.h"
#include "editor_session.h"
#include "editor_symbols.h"

#include <cstddef>
#include <cstring>

#include "engine/core/cvar.h"
#include "engine/renderer/render_settings_table.h"
#include "imgui.h"

namespace engine::editor {

namespace {

constexpr const char *kShowRenderingCvar = "editor.show_rendering";

/// The symbol a section of the renderer's settings is headed by; a
/// section the editor has no symbol for takes the settings gear.
Symbol section_symbol(const char *section) noexcept {
  struct SectionSymbol final {
    const char *section;
    Symbol symbol;
  };
  constexpr SectionSymbol kSymbols[] = {
      {"Fog", Symbol::Smooth},
      {"Exposure", Symbol::Sun},
      {"Post", Symbol::Eye},
      {"Lighting", Symbol::Bulb},
  };
  for (const SectionSymbol &entry : kSymbols) {
    if (std::strcmp(entry.section, section) == 0) {
      return entry.symbol;
    }
  }
  return Symbol::Gear;
}

/// Draws one setting as a property row, writing its cvar when the author
/// changes it, with the entry's tooltip on hover: a toggle as a switch, a
/// slider as a track and a value box, a choice as a menu.
void draw_setting(const renderer::RenderSettingEntry &entry) noexcept {
  switch (entry.kind) {
  case renderer::RenderSettingKind::Toggle: {
    bool value = core::cvar_get_bool(entry.cvar, false);
    begin_property(entry.label);
    if (toggle_switch(kPropertyValueId, &value)) {
      static_cast<void>(core::cvar_set_bool(entry.cvar, value));
    }
    end_property();
    break;
  }
  case renderer::RenderSettingKind::Slider: {
    float value = core::cvar_get_float(entry.cvar, entry.minValue);
    if (inspector_slider_float(entry.label, &value, entry.minValue,
                               entry.maxValue, "%.3f")) {
      static_cast<void>(core::cvar_set_float(entry.cvar, value));
    }
    break;
  }
  case renderer::RenderSettingKind::Choice: {
    const char *current = core::cvar_get_string(entry.cvar, "");
    int selected = -1;
    for (std::size_t i = 0U; i < entry.choiceCount; ++i) {
      if (std::strcmp(current, entry.choices[i]) == 0) {
        selected = static_cast<int>(i);
      }
    }
    if (inspector_combo(entry.label, &selected, entry.choices,
                        static_cast<int>(entry.choiceCount)) &&
        (selected >= 0)) {
      static_cast<void>(core::cvar_set_string(
          entry.cvar, entry.choices[static_cast<std::size_t>(selected)]));
    }
    break;
  }
  }
  if ((entry.tooltip[0] != '\0') && ImGui::IsItemHovered()) {
    ImGui::SetTooltip("%s", entry.tooltip);
  }
}

/// The settings from `first` that share its section, on one card under
/// the section's header; returns the index after them.
std::size_t draw_section(const renderer::RenderSettingEntry *entries,
                         std::size_t count, std::size_t first) noexcept {
  const char *section = entries[first].section;
  std::size_t end = first;
  while ((end < count) && (std::strcmp(entries[end].section, section) == 0)) {
    ++end;
  }
  if (section_header(section, section_symbol(section))) {
    begin_card();
    for (std::size_t i = first; i < end; ++i) {
      draw_setting(entries[i]);
    }
    end_card();
  }
  return end;
}

} // namespace

void register_rendering_panel_cvars() noexcept {
  static_cast<void>(core::cvar_register_bool(
      kShowRenderingCvar, false,
      "Toggle the editor Rendering panel (Window menu)"));
}

void draw_rendering_panel() noexcept {
  if (!core::cvar_get_bool(kShowRenderingCvar, false)) {
    return;
  }
  bool open = true;
  ImGui::SetNextWindowSize(ImVec2(editor_px(380.0F), editor_px(520.0F)),
                           ImGuiCond_FirstUseEver);
  if (ImGui::Begin("Rendering", &open)) {
    std::size_t count = 0U;
    const renderer::RenderSettingEntry *entries =
        renderer::render_setting_entries(&count);
    for (std::size_t i = 0U; i < count;) {
      i = draw_section(entries, count, i);
    }
  }
  ImGui::End();
  if (!open) {
    static_cast<void>(core::cvar_set_bool(kShowRenderingCvar, false));
  }
}

} // namespace engine::editor
