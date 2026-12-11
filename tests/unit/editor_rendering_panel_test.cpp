// Verifies the Rendering panel (editor_panels_rendering.h) on a headless
// ImGui frame: every entry of the renderer's settings table shows as a row
// under its section's header, and a click on a toggle's switch writes the
// cvar the entry names.

#if defined(__clang__) && (defined(__x86_64__) || defined(__i386__)) &&        \
    !defined(__PRFCHWINTRIN_H)
#define __PRFCHWINTRIN_H // NOLINT(bugprone-reserved-identifier)
#endif

#include "imgui.h"
#include "imgui_internal.h"

#include <cstddef>
#include <string>

#include "../test_harness.h"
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

/// The id the switch on `label`'s row takes in the panel's window.
ImGuiID switch_id(const char *label) noexcept {
  ImGui::NewFrame();
  ImGui::Begin("Rendering");
  ImGui::PushID(label);
  const ImGuiID id = ImGui::GetID("##value");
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
  const ImVec2 at = find_in_panel(switch_id(toggle->label));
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
  engine::editor::register_rendering_panel_cvars();
  register_setting_cvars();
  check_panel();
  ImGui::DestroyContext();
  engine::core::shutdown_cvars();
  engine::core::shutdown_logging();
  return g_tests.finish("editor_rendering_panel");
}
