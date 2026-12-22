// Implements the editor's number field (editor_number_field.h).

#include "editor_number_field.h"

#include "editor_session.h"

#include "imgui_internal.h"

#include <algorithm>
#include <cstdio>
#include <cstring>

namespace engine::editor {

namespace {

/// A float format's one "%.Nf": where it starts and ends in the format,
/// and N.
struct FloatSpec final {
  const char *start = nullptr;
  const char *end = nullptr;
  int decimals = 0;

  bool found() const noexcept { return start != nullptr; }
};

FloatSpec find_float_spec(const char *format) noexcept {
  const char *at = format;
  while ((*at != '\0') && ((at[0] != '%') || (at[1] == '%'))) {
    at += (*at == '%') ? 2 : 1;
  }
  if ((at[0] != '%') || (at[1] != '.')) {
    return {};
  }
  FloatSpec spec{at, at + 2, 0};
  while ((*spec.end >= '0') && (*spec.end <= '9')) {
    spec.decimals = (spec.decimals * 10) + (*spec.end - '0');
    ++spec.end;
  }
  return (*spec.end++ == 'f') ? spec : FloatSpec{};
}

/// The text being written: what is past `capacity` is dropped.
struct TextOut final {
  char *text = nullptr;
  std::size_t capacity = 0U;
  std::size_t length = 0U;

  void put(char c) noexcept {
    if ((length + 1U) < capacity) {
      text[length++] = c;
      text[length] = '\0';
    }
  }
  /// Format text from `from` to `to`, where "%%" stands for "%".
  void put_plain(const char *from, const char *to) noexcept {
    for (const char *at = from; at < to; ++at) {
      put(*at);
      if ((at[0] == '%') && (at[1] == '%')) {
        ++at;
      }
    }
  }
};

/// `value` with `decimals` decimals, less the zeros that end them.
void put_number(double value, int decimals, TextOut *out) noexcept {
  // A double's largest value has 309 digits before the point.
  char digits[352] = {};
  std::snprintf(digits, sizeof(digits), "%.*f", decimals, value);
  std::size_t length = std::strlen(digits);
  if (std::strchr(digits, '.') != nullptr) {
    while (digits[length - 1U] == '0') {
      --length;
    }
    if (digits[length - 1U] == '.') {
      --length;
    }
  }
  digits[length] = '\0';
  // A value that rounds to nothing keeps no sign of the side it is on.
  const char *shown = (std::strcmp(digits, "-0") == 0) ? "0" : digits;
  for (const char *at = shown; *at != '\0'; ++at) {
    out->put(*at);
  }
}

/// Draws the value of the field just drawn from the left of its frame, as
/// it stands while it is typed into: ImGui centres it, which gives a
/// column of numbers no edge to read down.
void draw_field_value(ImGuiDataType type, const void *value, const char *format,
                      ImU32 ink) noexcept {
  const ImGuiStyle &style = ImGui::GetStyle();
  const ImVec2 min = ImGui::GetItemRectMin();
  const ImVec2 max = ImGui::GetItemRectMax();
  const ImVec2 at(min.x + style.FramePadding.x, min.y + style.FramePadding.y);
  const float right = max.x - editor_px(4.0F);
  char text[128] = {};
  if (type == ImGuiDataType_Float) {
    number_text(static_cast<double>(*static_cast<const float *>(value)), format,
                std::max(right - at.x, 1.0F), text, sizeof(text));
  } else {
    ImGui::DataTypeFormatString(text, static_cast<int>(sizeof(text)), type,
                                value, format);
  }
  const ImVec4 clip(min.x, min.y, right, max.y);
  ImGui::GetWindowDrawList()->AddText(ImGui::GetFont(), ImGui::GetFontSize(),
                                      at, ink, text, nullptr, 0.0F, &clip);
}

} // namespace

bool number_field(const char *id, ImGuiDataType type, void *value,
                  const NumberDrag &drag) noexcept {
  const char *format = (drag.format != nullptr)
                           ? drag.format
                           : ImGui::DataTypeGetInfo(type)->PrintFmt;
  const ImGuiID item = ImGui::GetID(id);
  const ImU32 ink = ImGui::GetColorU32(ImGuiCol_Text);
  // ImGui's own drawing of the value is left clear and drawn over; text
  // being typed is ImGui's to draw.
  const bool typed = ImGui::TempInputIsActive(item);
  if (!typed) {
    ImGui::PushStyleColor(ImGuiCol_Text, IM_COL32(0, 0, 0, 0));
  }
  const bool changed = ImGui::DragScalar(id, type, value, drag.speed, drag.min,
                                         drag.max, format, drag.flags);
  if (!typed) {
    ImGui::PopStyleColor();
    // A field scrolled out of view, or in a collapsed window, draws none.
    if ((ImGui::GetItemID() == item) && ImGui::IsItemVisible()) {
      draw_field_value(type, value, format, ink);
    }
  }
  if (!ImGui::TempInputIsActive(item) &&
      (ImGui::IsItemHovered() || ImGui::IsItemActive())) {
    ImGui::SetMouseCursor(ImGuiMouseCursor_ResizeEW);
  }
  return changed;
}

void number_text(double value, const char *format, float width, char *out,
                 std::size_t capacity) noexcept {
  if ((out == nullptr) || (capacity == 0U)) {
    return;
  }
  out[0] = '\0';
  const FloatSpec spec = find_float_spec(format);
  if (!spec.found()) {
    std::snprintf(out, capacity, format, value);
    return;
  }
  for (int decimals = std::min(spec.decimals, 9); decimals >= 0; --decimals) {
    TextOut text{out, capacity};
    text.put_plain(format, spec.start);
    put_number(value, decimals, &text);
    text.put_plain(spec.end, spec.end + std::strlen(spec.end));
    if ((width <= 0.0F) || (ImGui::CalcTextSize(out).x <= width)) {
      return;
    }
  }
}

} // namespace engine::editor
