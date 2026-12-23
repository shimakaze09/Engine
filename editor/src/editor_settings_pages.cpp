// Implements the layout the settings windows share (editor_settings_pages.h).

#include "editor_settings_pages.h"

#include "editor_facet_controls.h"
#include "editor_session.h"

#include "imgui.h"

#include <algorithm>

namespace engine::editor {

namespace {

/// The list's width: the longest page name of any window with room to
/// spare, and the same in all of them.
constexpr float kPageListWidth = 170.0F;

/// The widest a page is. Past it a label and its value, or the two ends of
/// a note's line, are too far apart to be read together.
constexpr float kPageWidth = 640.0F;

} // namespace

void begin_page_list(const char *id) noexcept {
  ImGui::BeginChild(id, ImVec2(editor_px(kPageListWidth), 0.0F));
  // Room above the first row, so its fill is not cut by the child's edge.
  ImGui::Dummy(ImVec2(0.0F, editor_px(2.0F)));
  begin_rows();
}

void end_page_list() noexcept {
  end_rows();
  ImGui::EndChild();
}

void begin_page(const char *id, const char *title) noexcept {
  ImGui::SameLine(0.0F, editor_px(16.0F));
  const float width =
      std::min(ImGui::GetContentRegionAvail().x, editor_px(kPageWidth));
  ImGui::BeginChild(id, ImVec2(width, 0.0F));
  if (title == nullptr) {
    return;
  }
  push_title_font(1.4F);
  ImGui::TextUnformatted(title);
  pop_title_font();
  ImGui::Dummy(ImVec2(0.0F, editor_px(4.0F)));
}

void end_page() noexcept { ImGui::EndChild(); }

void page_heading(const char *label) noexcept {
  ImGui::Dummy(ImVec2(0.0F, editor_px(8.0F)));
  push_title_font();
  ImGui::TextUnformatted(label);
  pop_title_font();
}

} // namespace engine::editor
