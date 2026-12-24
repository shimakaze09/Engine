// Verifies the Rendering panel (editor_panels_rendering.h) on a headless
// ImGui frame: every entry of the renderer's settings table shows as a row
// under its section's header, and a click on a toggle's switch writes the
// cvar the entry names; a setting another leaves without effect says on its
// row what it needs; and no two rows answer to one id.

#include "editor_ui_fixture.h"

#include <cstddef>
#include <cstdio>
#include <cstring>
#include <string>

#include "../test_harness.h"
#include "editor_panel_windows.h"
#include "editor_panels_rendering.h"
#include "editor_theme.h"
#include "engine/core/cvar.h"
#include "engine/core/logging.h"
#include "engine/renderer/render_settings_table.h"

namespace {

using engine::renderer::RenderSettingEntry;
using engine::renderer::RenderSettingKind;

engine::tests::TestContext g_tests;

/// Registers each entry's cvar as the renderer does at start-up, with the
/// type its kind is backed by.
void register_setting_cvars() noexcept {
  std::size_t count = 0U;
  const RenderSettingEntry *entries =
      engine::renderer::render_setting_entries(&count);
  for (std::size_t i = 0U; i < count; ++i) {
    const RenderSettingEntry &entry = entries[i];
    switch (entry.kind) {
    case RenderSettingKind::Toggle:
      static_cast<void>(
          engine::core::cvar_register_bool(entry.cvar, false, entry.label));
      break;
    case RenderSettingKind::Slider:
      static_cast<void>(engine::core::cvar_register_float(
          entry.cvar, entry.minValue, entry.label));
      break;
    case RenderSettingKind::Choice:
      static_cast<void>(engine::core::cvar_register_string(
          entry.cvar, entry.choices[0], entry.label));
      break;
    }
  }
}

/// One frame of the panel; its text, as ImGui's log reads it.
std::string panel_frame() noexcept {
  ImGui::NewFrame();
  ImGui::LogToBuffer();
  engine::editor::draw_rendering_panel();
  std::string text = GImGui->LogBuffer.c_str();
  ImGui::LogFinish();
  ImGui::Render();
  return text;
}

/// The id the control on `entry`'s row takes in the panel's window: its
/// switch or its drop-down, or a slider's track.
ImGuiID control_id(const RenderSettingEntry &entry) noexcept {
  ImGui::NewFrame();
  ImGui::Begin("Rendering");
  ImGui::PushID(entry.label);
  const ImGuiID id = ImGui::GetID(
      (entry.kind == RenderSettingKind::Slider) ? "##track" : "##value");
  ImGui::PopID();
  ImGui::End();
  ImGui::EndFrame();
  return id;
}

/// Where `target` is in the panel, found by hovering across it while it
/// draws; (-1, -1) when no point hovers it.
ImVec2 find_in_panel(ImGuiID target) noexcept {
  const ImGuiWindow *window = ImGui::FindWindowByName("Rendering");
  if (window == nullptr) {
    return ImVec2(-1.0F, -1.0F);
  }
  for (float y = window->Pos.y; y < window->Pos.y + window->Size.y;
       y += 4.0F) {
    for (float x = window->Pos.x; x < window->Pos.x + window->Size.x;
         x += 8.0F) {
      ImGui::GetIO().AddMousePosEvent(x, y);
      static_cast<void>(panel_frame());
      if (GImGui->HoveredId == target) {
        return ImVec2(x, y);
      }
    }
  }
  return ImVec2(-1.0F, -1.0F);
}

void check_panel() noexcept {
  static_cast<void>(engine::core::cvar_set_bool("editor.show_rendering", true));
  static_cast<void>(panel_frame());
  const std::string text = panel_frame();
  std::size_t count = 0U;
  const RenderSettingEntry *entries =
      engine::renderer::render_setting_entries(&count);
  bool everyRow = count > 0U;
  const RenderSettingEntry *toggle = nullptr;
  for (std::size_t i = 0U; i < count; ++i) {
    everyRow = everyRow &&
               (text.find(entries[i].section) != std::string::npos) &&
               (text.find(entries[i].label) != std::string::npos);
    if ((toggle == nullptr) && (entries[i].kind == RenderSettingKind::Toggle)) {
      toggle = &entries[i];
    }
  }
  g_tests.check(everyRow,
                "every setting shows as a row under its section's header");
  g_tests.check(toggle != nullptr, "the table holds a toggle");
  if (toggle == nullptr) {
    return;
  }
  const bool before = engine::core::cvar_get_bool(toggle->cvar, false);
  const ImVec2 at = find_in_panel(control_id(*toggle));
  g_tests.check(at.x >= 0.0F, "a toggle's row holds a switch");
  ImGuiIO &io = ImGui::GetIO();
  io.AddMousePosEvent(at.x, at.y);
  static_cast<void>(panel_frame());
  io.AddMouseButtonEvent(ImGuiMouseButton_Left, true);
  static_cast<void>(panel_frame());
  io.AddMouseButtonEvent(ImGuiMouseButton_Left, false);
  static_cast<void>(panel_frame());
  g_tests.check(engine::core::cvar_get_bool(toggle->cvar, before) != before,
                "a click on the switch writes its cvar");
}

/// The first entry that has no effect as the settings stand.
const RenderSettingEntry *first_without_effect() noexcept {
  std::size_t count = 0U;
  const RenderSettingEntry *entries =
      engine::renderer::render_setting_entries(&count);
  for (std::size_t i = 0U; i < count; ++i) {
    if ((entries[i].applies != nullptr) && !entries[i].applies()) {
      return &entries[i];
    }
  }
  return nullptr;
}

/// Points at the control on `entry`'s row long enough for its tooltip, and
/// returns what then shows.
std::string row_help(const RenderSettingEntry &entry) {
  const ImVec2 at = find_in_panel(control_id(entry));
  ImGui::GetIO().AddMousePosEvent(at.x, at.y);
  std::string text;
  for (int i = 0; i < 45; ++i) {
    text = panel_frame();
  }
  return text;
}

/// `entry`, which another setting leaves without effect, is greyed and says
/// what it needs; once `give` has set that, it does not.
void check_greyed_row(const RenderSettingEntry *entry, void (*give)()) {
  g_tests.check((entry != nullptr) && (entry->needs != nullptr),
                "a setting without effect names what it needs");
  if ((entry == nullptr) || (entry->needs == nullptr)) {
    return;
  }
  const std::string greyed = row_help(*entry);
  g_tests.check((greyed.find(entry->tooltip) != std::string::npos) &&
                    (greyed.find(entry->needs) != std::string::npos),
                "its row says what it does and what it needs");
  give();
  g_tests.check(entry->applies(), "that given, it has an effect");
  const std::string lit = row_help(*entry);
  g_tests.check((lit.find(entry->tooltip) != std::string::npos) &&
                    (lit.find(entry->needs) == std::string::npos),
                "and its row only says what it does");
}

void check_greyed_rows() {
  // As the renderer registers them: ambient occlusion is on, and the
  // scene's own Fog decides.
  static_cast<void>(engine::core::cvar_set_bool("r_ssao", true));
  static_cast<void>(engine::core::cvar_set_string("r_fog_source", "scene"));
  check_greyed_row(first_without_effect(), []() {
    static_cast<void>(engine::core::cvar_set_string("r_fog_source", "cvars"));
  });
  // How much occlusion direct light takes means nothing without any.
  static_cast<void>(engine::core::cvar_set_bool("r_ssao", false));
  const RenderSettingEntry *occlusion = first_without_effect();
  g_tests.check((occlusion != nullptr) &&
                    (std::strcmp(occlusion->cvar, "r_ssao_direct") == 0),
                "Direct Occlusion has no effect without Ambient Occlusion");
  check_greyed_row(occlusion, []() {
    static_cast<void>(engine::core::cvar_set_bool("r_ssao", true));
  });
}

/// Over the panel made tall enough to show every row.
void check_ids() {
  ImGui::GetIO().DisplaySize.y = 2000.0F;
  ImGui::SetWindowPos("Rendering", ImVec2(0.0F, 0.0F));
  ImGui::SetWindowSize("Rendering", ImVec2(420.0F, 2000.0F));
  static_cast<void>(panel_frame());
  static_cast<void>(panel_frame());
  const ImGuiWindow *const window = ImGui::FindWindowByName("Rendering");
  const std::string shared = engine::tests::find_shared_ids(
      window->Rect(), []() { static_cast<void>(panel_frame()); });
  if (!shared.empty()) {
    std::fprintf(stderr, "rows under one id at%s\n", shared.c_str());
  }
  g_tests.check(shared.empty() && (window->ScrollMax.y == 0.0F),
                "no two rows of the whole panel answer to one id");
}

} // namespace

int main() {
  static_cast<void>(engine::core::initialize_logging());
  if (!engine::core::initialize_cvars()) {
    return 96;
  }
  IMGUI_CHECKVERSION();
  ImGui::CreateContext();
  ImGuiIO &io = ImGui::GetIO();
  io.DisplaySize = ImVec2(1280.0F, 900.0F);
  io.DeltaTime = 1.0F / 60.0F;
  io.IniFilename = nullptr;
  io.ConfigInputTrickleEventQueue = false;
  unsigned char *pixels = nullptr;
  int width = 0;
  int height = 0;
  io.Fonts->GetTexDataAsRGBA32(&pixels, &width, &height);
  engine::editor::register_editor_theme();
  engine::editor::paint_editor_theme();
  engine::editor::register_panel_cvars();
  register_setting_cvars();
  check_panel();
  check_greyed_rows();
  check_ids();
  ImGui::DestroyContext();
  engine::core::shutdown_cvars();
  engine::core::shutdown_logging();
  return g_tests.finish("editor_rendering_panel");
}
