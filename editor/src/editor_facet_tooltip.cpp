// Implements Facet's tooltips (editor_facet_tooltip.h).

#include "editor_facet_tooltip.h"

#include "imgui_internal.h"

#include <cstdarg>

namespace engine::editor {

namespace {

/// Writes the text in this frame's tooltip: a new one in place of an
/// earlier one under ImGuiTooltipFlags_OverridePrevious, the same one again
/// without it.
void draw_tooltip(ImGuiTooltipFlags flags, const char *format,
                  va_list args) noexcept {
  if (!ImGui::BeginTooltipEx(flags, ImGuiWindowFlags_None)) {
    return;
  }
  // About sixty letters a line.
  ImGui::PushTextWrapPos(ImGui::GetFontSize() * 26.0F);
  ImGui::TextV(format, args);
  ImGui::PopTextWrapPos();
  ImGui::EndTooltip();
}

} // namespace

void show_tooltip(const char *format, ...) noexcept {
  va_list args;
  va_start(args, format);
  draw_tooltip(ImGuiTooltipFlags_OverridePrevious, format, args);
  va_end(args);
}

void show_item_tooltip(const char *format, ...) noexcept {
  if (!ImGui::IsItemHovered(ImGuiHoveredFlags_ForTooltip)) {
    return;
  }
  va_list args;
  va_start(args, format);
  draw_tooltip(ImGuiTooltipFlags_OverridePrevious, format, args);
  va_end(args);
}

void add_tooltip(const char *format, ...) noexcept {
  va_list args;
  va_start(args, format);
  draw_tooltip(ImGuiTooltipFlags_None, format, args);
  va_end(args);
}

} // namespace engine::editor
