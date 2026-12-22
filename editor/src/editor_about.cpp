// Implements Help > About (editor_about.h).

#include "editor_about.h"

#include "imgui.h"

#include "engine/core/engine_version.h"

#include "editor_dialog.h"
#include "editor_facet_controls.h"
#include "editor_facet_properties.h"
#include "editor_session.h"
#include "editor_theme.h"

namespace engine::editor {

namespace {

constexpr const char *kPopup = "About Engine";

/// The icon with the engine's name and version beside it.
void draw_name() noexcept {
  const float side = editor_px(64.0F);
  const ImVec2 at = ImGui::GetCursorScreenPos();
  draw_app_icon(ImGui::GetWindowDrawList(), at, side);
  ImGui::Dummy(ImVec2(side, side));
  ImGui::SameLine(0.0F, editor_px(18.0F));
  ImGui::BeginGroup();
  ImGui::Dummy(ImVec2(0.0F, editor_px(2.0F)));
  push_title_font(1.5F);
  ImGui::TextUnformatted("Engine");
  pop_title_font();
  ImGui::PushStyleColor(ImGuiCol_Text, theme_tone_color(ThemeTone::Secondary));
  ImGui::Text("Version %s", core::engine_version_string());
  ImGui::PopStyleColor();
  ImGui::EndGroup();
}

void build_row(const char *label, const char *value) noexcept {
  begin_property(label);
  ImGui::AlignTextToFramePadding();
  ImGui::TextUnformatted(value);
  end_property();
}

} // namespace

void open_about() noexcept { ImGui::OpenPopup(kPopup); }

void draw_about() noexcept {
  Dialog dialog{};
  dialog.id = kPopup;
  if (!begin_dialog(dialog)) {
    return;
  }
  draw_name();
  ImGui::Dummy(ImVec2(0.0F, editor_px(4.0F)));
  begin_card();
  build_row("Revision", ENGINE_BUILD_DESCRIBE);
  build_row("Compiler", ENGINE_BUILD_COMPILER);
  build_row("Configuration", ENGINE_BUILD_TYPE);
  build_row("Platform", ENGINE_BUILD_PLATFORM);
  build_row("Floating point", ENGINE_BUILD_FLOAT);
  end_card();
  constexpr DialogButton kButtons[] = {
      {"Copy Build Info", DialogButtonRole::Other,
       "The build as one line, for a bug report"},
      {"Close", DialogButtonRole::Close, nullptr},
  };
  switch (dialog_buttons(kButtons)) {
  case 0:
    ImGui::SetClipboardText(core::engine_build_id());
    break;
  case 1:
    ImGui::CloseCurrentPopup();
    break;
  default:
    break;
  }
  end_dialog();
}

} // namespace engine::editor
