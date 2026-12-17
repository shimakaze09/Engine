// Implements the Inspector's numeric widgets declared in
// editor_inspector_widgets.h. One draft is enough: ImGui has one active
// text field at a time, and the draft is keyed by that field's id so it
// never follows a different widget. A multi-component field draws one
// single widget per component, each under its own id, so each keeps its
// own text-input session, as ImGui's own DragFloat3 does; together they
// sit in one joined frame, each segment opening with its letter.

#include "editor_inspector_widgets.h"

#if defined(__clang__) && (defined(__x86_64__) || defined(__i386__)) &&        \
    !defined(__PRFCHWINTRIN_H)
#define __PRFCHWINTRIN_H // NOLINT(bugprone-reserved-identifier)
#endif

#include "imgui.h"
#include "imgui_internal.h"

#include "editor_facet_controls.h"
#include "editor_session.h"
#include "editor_theme.h"

#include "engine/math/color_space.h"

#include <algorithm>
#include <cfloat>
#include <cmath>
#include <cstddef>
#include <cstdio>
#include <cstring>

namespace engine::editor {

namespace {

/// The value typed so far into the one field being edited by text.
struct TextEntryDraft final {
  ImGuiID id = 0U;
  double value = 0.0;
  bool active = false;
};

TextEntryDraft g_draft{};

/// The draft for the widget about to be drawn, or the stored value when
/// no text edit is in progress on it.
template <typename T> T entry_start(ImGuiID id, const T *value) noexcept {
  if (g_draft.active && (g_draft.id == id)) {
    return static_cast<T>(g_draft.value);
  }
  return *value;
}

/// Finishes one widget drawn this frame with `draft` as its value.
/// `typing` says the widget is in a text-input session right now: the
/// draft is kept and nothing is reported. On the frame a session ends
/// after an edit, the draft is written to `value` and reported once,
/// unless Escape ended it. Outside a session a change is a scrub and
/// applies at once.
template <typename T>
bool entry_finish(ImGuiID id, bool typing, bool changed, T draft,
                  T *value) noexcept {
  const bool held = g_draft.active && (g_draft.id == id);
  if (typing) {
    if (changed || held) {
      g_draft.active = true;
      g_draft.id = id;
      g_draft.value = static_cast<double>(draft);
    }
    return false;
  }
  if (held) {
    g_draft.active = false;
    if (!ImGui::IsItemDeactivatedAfterEdit() ||
        ImGui::IsKeyPressed(ImGuiKey_Escape, false)) {
      return false;
    }
    *value = draft;
    return true;
  }
  if (changed) {
    *value = draft;
  }
  return changed;
}

/// The most components a lettered field has: a vector's four, a colour's
/// four channels.
constexpr int kMaxComponents = 4;

/// Component `index`'s letter in `letters`.
char component_letter(ComponentLetters letters, int index) noexcept {
  switch (letters) {
  case ComponentLetters::Rgba:
    return "RGBA"[index];
  case ComponentLetters::Uv:
    return "UV"[std::min(index, 1)];
  case ComponentLetters::Xyzw:
    break;
  }
  return "XYZW"[index];
}

/// The colour component `index`'s letter is drawn in: the axis colours,
/// which red, green and blue and U and V share, and the secondary text
/// colour for W and A. The letter carries the meaning; the colour repeats
/// it for a glance.
ImU32 component_ink(int index) noexcept {
  const ThemeTokens &tokens = current_theme_tokens();
  switch (index) {
  case 0:
    return theme_color_u32(tokens.axisX);
  case 1:
    return theme_color_u32(tokens.axisY);
  case 2:
    return theme_color_u32(tokens.axisZ);
  default:
    return theme_color_u32(tokens.textSecondary);
  }
}

/// A component letter's size against the value text: a step smaller and
/// semibold, so it reads as a tag rather than as part of the number.
constexpr float kLetterScale = 0.85F;

/// How one lettered field is laid out: `count` equal segments from
/// `origin`, each with its letter `margin` pixels in and its value past
/// the first `inset` pixels.
struct LetteredLayout final {
  ImVec2 origin{};
  float segment = 0.0F;
  float height = 0.0F;
  float margin = 0.0F;
  float inset = 0.0F;
  int count = 0;
};

/// The room between a segment's edge and its letter.
float letter_margin() noexcept {
  return std::round(ImGui::GetStyle().FramePadding.x * 0.75F);
}

/// The room before a segment's value: the frame's inner margin, the
/// widest of the field's letters, and a gap.
float letter_inset(int count, ComponentLetters letters) noexcept {
  const ImGuiStyle &style = ImGui::GetStyle();
  push_title_font(kLetterScale);
  float widest = 0.0F;
  for (int i = 0; i < count; ++i) {
    const char letter = component_letter(letters, i);
    widest = std::max(widest, ImGui::CalcTextSize(&letter, &letter + 1).x);
  }
  pop_title_font();
  return letter_margin() + widest + std::round(style.FramePadding.x * 0.5F);
}

/// The narrowest a field of `count` segments reads at: each holds its
/// letter and `sample`, a typical value as the field formats it.
float lettered_min_width(int count, ComponentLetters letters,
                         const char *sample) noexcept {
  const float each = letter_inset(count, letters) +
                     ImGui::CalcTextSize(sample).x +
                     ImGui::GetStyle().FramePadding.x;
  return each * static_cast<float>(count);
}

LetteredLayout lettered_layout(int count, float inset) noexcept {
  LetteredLayout layout{};
  layout.origin = ImGui::GetCursorScreenPos();
  layout.height = ImGui::GetFrameHeight();
  layout.margin = letter_margin();
  layout.inset = inset;
  layout.count = count;
  // Equal shares of the row, never wider: a row too narrow for its
  // values clips their digits inside the field, as Unity's and Unreal's
  // vector fields do, rather than running past the panel's edge.
  layout.segment = std::max(
      std::floor(ImGui::CalcItemWidth() / static_cast<float>(count)), 1.0F);
  return layout;
}

/// The joined frame behind every segment, with a hairline between
/// segments: the segments' own frames are clear, so only a hovered or
/// active one shows its own.
void draw_joined_frame(const LetteredLayout &layout) noexcept {
  ImDrawList *list = ImGui::GetWindowDrawList();
  const ImVec2 max(layout.origin.x + (layout.segment *
                                      static_cast<float>(layout.count)),
                   layout.origin.y + layout.height);
  list->AddRectFilled(layout.origin, max, ImGui::GetColorU32(ImGuiCol_FrameBg),
                      ImGui::GetStyle().FrameRounding);
  const ImU32 hairline = theme_color_u32(current_theme_tokens().hairline);
  for (int i = 1; i < layout.count; ++i) {
    const float x = layout.origin.x + (layout.segment * static_cast<float>(i));
    list->AddLine(ImVec2(x, layout.origin.y + 1.0F),
                  ImVec2(x, max.y - 1.0F), hairline);
  }
}

/// Draws segment `index`'s letter over its frame, so a hovered segment's
/// fill never hides it.
void draw_letter(const LetteredLayout &layout, int index,
                 char letter) noexcept {
  const float x = layout.origin.x +
                  (layout.segment * static_cast<float>(index)) + layout.margin;
  push_title_font(kLetterScale);
  const float y =
      layout.origin.y + std::round((layout.height - ImGui::GetFontSize()) * 0.5F);
  ImGui::GetWindowDrawList()->AddText(ImVec2(x, y), component_ink(index),
                                      &letter, &letter + 1);
  pop_title_font();
}

/// `format` behind enough spaces to clear a segment's letter. A drag
/// centres its text across its frame, so the spaces put the number's
/// centre in the room right of the letter, and a long number starts
/// there; ImGui trims them before a typed edit.
void lettered_format(const char *format, float inset, char *out,
                     std::size_t size) noexcept {
  const int spaces = label_pad_spaces(inset);
  std::snprintf(out, size, "%*s%s", spaces, "", format);
}

/// A typical value as `format` writes it, for lettered_min_width.
void format_sample(const char *format, char *out, std::size_t size) noexcept {
  // ImGui returns the format itself, not the buffer, when nothing
  // follows the specifier, so its result is what is read.
  char scratch[32] = {};
  const char *trimmed =
      ImParseFormatTrimDecorations(format, scratch, sizeof(scratch));
  if (std::strchr(trimmed, 'd') != nullptr) {
    std::snprintf(out, size, trimmed, -1);
  } else {
    std::snprintf(out, size, trimmed, -1.0);
  }
}

/// Draws `count` components as one lettered field on `label`'s property
/// row, stacked under the label when the row cannot give each segment
/// room for its letter and `sample`: `draw(index, inset)` draws component
/// `index`'s widget, which fills its segment and keeps its first `inset`
/// pixels for the letter.
template <typename DrawFn>
bool draw_lettered(const char *label, int count, ComponentLetters letters,
                   const char *sample, DrawFn draw) noexcept {
  const int components = std::clamp(count, 1, kMaxComponents);
  begin_property(label, lettered_min_width(components, letters, sample));
  const LetteredLayout layout =
      lettered_layout(components, letter_inset(components, letters));
  draw_joined_frame(layout);
  ImGui::BeginGroup();
  ImGui::PushStyleColor(ImGuiCol_FrameBg, IM_COL32(0, 0, 0, 0));
  ImGui::PushStyleVar(ImGuiStyleVar_FramePadding,
                      ImVec2(layout.inset, ImGui::GetStyle().FramePadding.y));
  bool changed = false;
  for (int i = 0; i < components; ++i) {
    const char letter = component_letter(letters, i);
    ImGui::PushID(i);
    ImGui::SetCursorScreenPos(ImVec2(
        layout.origin.x + (layout.segment * static_cast<float>(i)),
        layout.origin.y));
    ImGui::SetNextItemWidth(layout.segment);
    ImGui::LogText("%c ", letter);
    changed = draw(i, layout.inset) || changed;
    draw_letter(layout, i, letter);
    ImGui::PopID();
  }
  ImGui::PopStyleVar();
  ImGui::PopStyleColor();
  ImGui::EndGroup();
  end_property();
  return changed;
}

/// A colour channel's 8-bit code at its widest, for lettered_min_width.
constexpr const char *kChannelCodeSample = "255";

/// One colour channel as an 8-bit code of its sRGB encoding, committed
/// like inspector_drag_float; `open` leaves an HDR channel unbounded.
bool draw_channel_code(float *encoded, float inset, bool open) noexcept {
  begin_property("##code");
  const ImGuiID id = ImGui::GetID(kPropertyValueId);
  const auto shown =
      static_cast<int>(std::lround(std::max(*encoded, 0.0F) * 255.0F));
  int code = entry_start(id, &shown);
  char format[80] = {};
  lettered_format("%d", inset, format, sizeof(format));
  const bool changed = ImGui::DragInt(kPropertyValueId, &code, 1.0F, 0,
                                      open ? 0 : 255, format);
  int committed = shown;
  const bool result = entry_finish(id, ImGui::TempInputIsActive(id), changed,
                                   code, &committed);
  end_property();
  if (result) {
    *encoded = static_cast<float>(committed) / 255.0F;
  }
  return result;
}

/// The colour's swatch: its picker opens on a click. The channel fields
/// beside it are the keyboard's way in, so the swatch is left out of
/// keyboard navigation and Tab moves from channel to channel.
bool draw_color_swatch(float *shown, int channels, int flags) noexcept {
  const bool alpha = channels == 4;
  const float side = ImGui::GetFrameHeight();
  ImGui::PushItemFlag(ImGuiItemFlags_NoNav, true);
  const bool clicked = ImGui::ColorButton(
      "##swatch", ImVec4(shown[0], shown[1], shown[2], alpha ? shown[3] : 1.0F),
      (alpha ? ImGuiColorEditFlags_AlphaPreviewHalf
             : ImGuiColorEditFlags_NoAlpha) |
          ImGuiColorEditFlags_NoDragDrop,
      ImVec2(side, side));
  ImGui::PopItemFlag();
  if (clicked) {
    ImGui::OpenPopup("##picker");
  }
  bool picked = false;
  if (ImGui::BeginPopup("##picker")) {
    const int pickerFlags = flags | ImGuiColorEditFlags_NoSidePreview;
    picked =
        alpha ? ImGui::ColorPicker4("##picker_value", shown,
                                    pickerFlags | ImGuiColorEditFlags_AlphaBar)
              : ImGui::ColorPicker3("##picker_value", shown, pickerFlags);
    ImGui::EndPopup();
  }
  return picked;
}

/// Shared body of the three- and four-channel linear colour fields. A
/// fourth channel is coverage, not light, so it is shown and written back
/// unconverted.
bool linear_color_field(const char *label, float *linear, int channels,
                        int flags) noexcept {
  if (linear == nullptr) {
    return false;
  }
  float shown[4] = {};
  for (int i = 0; i < channels; ++i) {
    shown[i] = (i < 3) ? math::linear_to_srgb(linear[i]) : linear[i];
  }
  const float before[4] = {shown[0], shown[1], shown[2], shown[3]};
  const bool asFloats = (flags & ImGuiColorEditFlags_Float) != 0;
  char sample[32] = {};
  format_sample(asFloats ? "%.3f" : "%d", sample, sizeof(sample));
  const float swatch =
      ImGui::GetFrameHeight() + ImGui::GetStyle().ItemInnerSpacing.x;
  begin_property(label, swatch + lettered_min_width(
                                     channels, ComponentLetters::Rgba,
                                     asFloats ? sample : kChannelCodeSample));
  bool edited = draw_color_swatch(shown, channels, flags);
  ImGui::SameLine(0.0F, ImGui::GetStyle().ItemInnerSpacing.x);
  ImGui::SetNextItemWidth(-FLT_MIN);
  const bool open = (flags & ImGuiColorEditFlags_HDR) != 0;
  if (asFloats) {
    edited = inspector_drag_floats(
                 "##channels", shown, channels, ComponentLetters::Rgba,
                 DragRange{1.0F / 255.0F, 0.0F, open ? 0.0F : 1.0F}) ||
             edited;
  } else {
    edited = draw_lettered("##channels", channels, ComponentLetters::Rgba,
                           kChannelCodeSample,
                           [&](int i, float inset) noexcept {
                             return draw_channel_code(&shown[i], inset,
                                                      open && (i < 3));
                           }) ||
             edited;
  }
  end_property();
  bool changed = false;
  for (int i = 0; edited && (i < channels); ++i) {
    if (shown[i] != before[i]) {
      linear[i] = (i < 3) ? math::srgb_to_linear(shown[i]) : shown[i];
      changed = true;
    }
  }
  return changed;
}

} // namespace

bool inspector_input_float(const char *label, float *value) noexcept {
  begin_property(label);
  const ImGuiID id = ImGui::GetID(kPropertyValueId);
  float draft = entry_start(id, value);
  const bool changed = ImGui::InputFloat(kPropertyValueId, &draft);
  const bool result =
      entry_finish(id, ImGui::IsItemActive(), changed, draft, value);
  end_property();
  return result;
}

bool inspector_input_int(const char *label, std::int32_t *value) noexcept {
  begin_property(label);
  const ImGuiID id = ImGui::GetID(kPropertyValueId);
  std::int32_t draft = entry_start(id, value);
  const bool changed =
      ImGui::InputScalar(kPropertyValueId, ImGuiDataType_S32, &draft);
  const bool result =
      entry_finish(id, ImGui::IsItemActive(), changed, draft, value);
  end_property();
  return result;
}

bool inspector_input_uint(const char *label, std::uint32_t *value) noexcept {
  begin_property(label);
  const ImGuiID id = ImGui::GetID(kPropertyValueId);
  std::uint32_t draft = entry_start(id, value);
  const bool changed =
      ImGui::InputScalar(kPropertyValueId, ImGuiDataType_U32, &draft);
  const bool result =
      entry_finish(id, ImGui::IsItemActive(), changed, draft, value);
  end_property();
  return result;
}

bool inspector_drag_float(const char *label, float *value, float speed,
                          float min, float max, const char *format) noexcept {
  begin_property(label);
  const ImGuiID id = ImGui::GetID(kPropertyValueId);
  float draft = entry_start(id, value);
  const bool changed =
      ImGui::DragFloat(kPropertyValueId, &draft, speed, min, max, format);
  const bool result = entry_finish(id, ImGui::TempInputIsActive(id), changed,
                                   draft, value);
  end_property();
  return result;
}

namespace {

/// The slider of a labelled row: ImGui's slider takes the input, drawn as
/// Facet's thin track, filled in the accent to the knob. A scrub applies
/// live; Ctrl+click types, committed when the edit ends.
bool slider_track(float *value, float min, float max, float width) noexcept {
  const ImGuiID id = ImGui::GetID("##track");
  float draft = entry_start(id, value);
  ImGui::PushStyleColor(ImGuiCol_FrameBg, IM_COL32(0, 0, 0, 0));
  ImGui::PushStyleColor(ImGuiCol_FrameBgHovered, IM_COL32(0, 0, 0, 0));
  ImGui::PushStyleColor(ImGuiCol_FrameBgActive, IM_COL32(0, 0, 0, 0));
  ImGui::PushStyleColor(ImGuiCol_SliderGrab, IM_COL32(0, 0, 0, 0));
  ImGui::PushStyleColor(ImGuiCol_SliderGrabActive, IM_COL32(0, 0, 0, 0));
  ImGui::SetNextItemWidth(width);
  const bool typing = ImGui::TempInputIsActive(id);
  const bool changed =
      ImGui::SliderFloat("##track", &draft, min, max, typing ? "%.3f" : "");
  ImGui::PopStyleColor(5);
  const bool result = entry_finish(id, ImGui::TempInputIsActive(id), changed,
                                   draft, value);
  if (ImGui::TempInputIsActive(id)) {
    return result;
  }
  const ImVec2 lo = ImGui::GetItemRectMin();
  const ImVec2 hi = ImGui::GetItemRectMax();
  const float knob = std::round(ImGui::GetFrameHeight() * 0.3F);
  const float left = lo.x + knob;
  const float right = hi.x - knob;
  const float t = (max > min) ? std::clamp((draft - min) / (max - min), 0.0F, 1.0F)
                              : 0.0F;
  const float x = left + ((right - left) * t);
  const float y = (lo.y + hi.y) * 0.5F;
  const float half = editor_px(2.0F);
  const ThemeTokens &tokens = current_theme_tokens();
  ImDrawList *list = ImGui::GetWindowDrawList();
  list->AddRectFilled(ImVec2(left, y - half), ImVec2(right, y + half),
                      theme_color_u32(tokens.track), half);
  list->AddRectFilled(ImVec2(left, y - half), ImVec2(x, y + half),
                      theme_color_u32(current_accent_colors().base), half);
  list->AddCircleFilled(ImVec2(x, y), knob, IM_COL32_WHITE);
  list->AddCircle(ImVec2(x, y), knob, theme_color_u32(tokens.hairlineStrong), 0,
                  editor_px(1.0F));
  return result;
}

} // namespace

bool inspector_slider_float(const char *label, float *value, float min,
                            float max, const char *format) noexcept {
  begin_property(label);
  // A labelled row is a track and a box holding the value, as the Facet
  // mockup and macOS set a slider out; a segment of a lettered field has
  // no room for both and stays one ImGui slider.
  const bool labelled = ImGui::FindRenderedTextEnd(label) != label;
  bool result = false;
  if (labelled) {
    const float width = ImGui::CalcItemWidth();
    const float gap = ImGui::GetStyle().ItemInnerSpacing.x;
    const float box = std::min(editor_px(64.0F), width * 0.4F);
    const bool slid = slider_track(value, min, max, width - box - gap);
    ImGui::SameLine(0.0F, gap);
    ImGui::SetNextItemWidth(box);
    const bool typed = inspector_drag_float("##box", value,
                                            (max - min) / 200.0F, min, max,
                                            format);
    result = slid || typed;
  } else {
    const ImGuiID id = ImGui::GetID(kPropertyValueId);
    float draft = entry_start(id, value);
    const bool changed =
        ImGui::SliderFloat(kPropertyValueId, &draft, min, max, format);
    result = entry_finish(id, ImGui::TempInputIsActive(id), changed, draft,
                          value);
  }
  end_property();
  return result;
}

bool inspector_combo(const char *label, int *index, const char *const *names,
                     int count) noexcept {
  begin_property(label);
  const bool changed = combo(kPropertyValueId, index, names, count);
  end_property();
  return changed;
}

bool inspector_input_floats(const char *label, float *values, int count,
                            ComponentLetters letters) noexcept {
  char sample[32] = {};
  format_sample("%.3f", sample, sizeof(sample));
  return draw_lettered(
      label, count, letters, sample, [&](int i, float) noexcept {
        return inspector_input_float("##component", &values[i]);
      });
}

bool inspector_drag_floats(const char *label, float *values, int count,
                           ComponentLetters letters, const DragRange &range,
                           const char *format) noexcept {
  char sample[32] = {};
  format_sample(format, sample, sizeof(sample));
  return draw_lettered(
      label, count, letters, sample, [&](int i, float inset) noexcept {
        char padded[80] = {};
        lettered_format(format, inset, padded, sizeof(padded));
        return inspector_drag_float("##component", &values[i], range.speed,
                                    range.min, range.max, padded);
      });
}

bool inspector_drag_float3(const char *label, float *values, float speed,
                           float min, float max, const char *format) noexcept {
  return inspector_drag_floats(label, values, 3, ComponentLetters::Xyzw,
                               DragRange{speed, min, max}, format);
}

bool inspector_slider_float3(const char *label, float *values, float min,
                             float max, const char *format) noexcept {
  char sample[32] = {};
  format_sample(format, sample, sizeof(sample));
  return draw_lettered(label, 3, ComponentLetters::Xyzw, sample,
                       [&](int i, float inset) noexcept {
                         char padded[80] = {};
                         lettered_format(format, inset, padded,
                                         sizeof(padded));
                         return inspector_slider_float("##component",
                                                       &values[i], min, max,
                                                       padded);
                       });
}

bool inspector_linear_color3(const char *label, float *linear,
                             int flags) noexcept {
  return linear_color_field(label, linear, 3, flags);
}

bool inspector_linear_color4(const char *label, float *linear,
                             int flags) noexcept {
  return linear_color_field(label, linear, 4, flags);
}

} // namespace engine::editor
