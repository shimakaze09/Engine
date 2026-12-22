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

#include "editor_facet_combos.h"
#include "editor_facet_controls.h"
#include "editor_facet_properties.h"
#include "editor_facet_tooltip.h"
#include "editor_number_field.h"
#include "editor_session.h"
#include "editor_theme.h"

#include "engine/math/color_space.h"

#include <algorithm>
#include <cfloat>
#include <cmath>
#include <cstddef>
#include <cstdio>
#include <limits>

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
/// `holding` says the edit is still going on, typed or, in a field that
/// reports once, dragged: the draft is kept, from the frame the field was
/// taken up, and nothing is reported. Shown a value that moves under the
/// text, as a running game's does, ImGui would take the difference for an
/// edit. On the frame it ends, the draft is written to `value` and reported
/// once if it was edited, unless Escape ended it. Otherwise a change is a
/// scrub and applies at once.
template <typename T>
bool entry_finish(ImGuiID id, bool holding, bool changed, T draft,
                  T *value) noexcept {
  if (holding) {
    g_draft = TextEntryDraft{id, static_cast<double>(draft), true};
    return false;
  }
  if (g_draft.active && (g_draft.id == id)) {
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

/// How far a value moves per pixel dragged where its field gives no speed:
/// faster the larger the value is, so 0.5 is set finely and 5000 is still
/// within reach of one drag.
float speed_for(double value) noexcept {
  const auto size = static_cast<float>(std::fabs(value));
  return 0.01F * std::max(1.0F, std::sqrt(size));
}

/// The widest a number's field is on a page with room to spare, and one
/// component's part of a lettered field there.
constexpr float kNumberWidth = 160.0F;
constexpr float kSegmentWidth = 90.0F;

/// How one drag field moves and shows its value.
template <typename T> struct ScalarDrag final {
  float speed = 0.0F;
  T min = T{};
  T max = T{};
  /// ImGui's own for the type when nullptr.
  const char *format = nullptr;
  /// Whether a scrub hands each value over as it moves, or only the last
  /// one, when the field is let go.
  bool live = true;
};

/// Draws one drag field on `label`'s property row: dragged sideways it
/// scrubs `*value`, clicked it is typed into, and what is typed is handed
/// over when the edit ends. True on the frame `*value` changed.
template <typename T>
bool drag_scalar(const char *label, ImGuiDataType type, T *value,
                 const ScalarDrag<T> &drag) noexcept {
  begin_property(label);
  cap_value_width(kNumberWidth);
  const ImGuiID id = ImGui::GetID(kPropertyValueId);
  T draft = entry_start(id, value);
  const bool changed =
      number_field(kPropertyValueId, type, &draft,
                   NumberDrag{drag.speed, &drag.min, &drag.max, drag.format});
  const bool holding =
      ImGui::TempInputIsActive(id) || (!drag.live && ImGui::IsItemActive());
  const bool result = entry_finish(id, holding, changed, draft, value);
  end_property();
  return result;
}

/// A whole number's drag from `min` up to the most its type holds, slow
/// enough that a short drag steps through small ones.
template <typename T> ScalarDrag<T> whole_number_drag(T value, T min) noexcept {
  ScalarDrag<T> drag{};
  drag.speed = speed_for(static_cast<double>(value)) * 10.0F;
  drag.min = min;
  drag.max = std::numeric_limits<T>::max();
  return drag;
}

/// The most components a lettered field has: a vector's four, a colour's
/// four channels.
constexpr int kMaxComponents = 4;

/// Two values a lettered field's room is measured by. It stands beside the
/// row's label where each segment holds its letter and `usual`, under the
/// label where not, and without its letters where a segment does not hold
/// its letter and `least`.
struct ValueSamples final {
  const char *usual = "";
  const char *least = "";
};

/// A vector's, whatever its own format, so all of a panel's vectors sit
/// beside their labels or all under them. A number gives up a decimal
/// before it does its letter.
constexpr ValueSamples kVectorSamples{"-1.25", "-1.2"};

/// A colour channel's: its 8-bit code at its widest, which is a wrong
/// code with a digit less.
constexpr ValueSamples kChannelSamples{"255", "255"};

/// Component `index`'s letter in `letters`, or the word for one end of a
/// range.
const char *component_letter(ComponentLetters letters, int index) noexcept {
  static constexpr const char *kXyzw[kMaxComponents] = {"X", "Y", "Z", "W"};
  static constexpr const char *kRgba[kMaxComponents] = {"R", "G", "B", "A"};
  switch (letters) {
  case ComponentLetters::Rgba:
    return kRgba[index];
  case ComponentLetters::Uv:
    return (index == 0) ? "U" : "V";
  case ComponentLetters::Range:
    return (index == 0) ? "Min" : "Max";
  case ComponentLetters::Xyzw:
    break;
  }
  return kXyzw[index];
}

/// The colour component `index`'s letter is drawn in: the axis colours,
/// which red, green and blue and U and V share, and the secondary text
/// colour for W, A and the ends of a range. The letter carries the
/// meaning; the colour repeats it for a glance.
ImU32 component_ink(ComponentLetters letters, int index) noexcept {
  const ThemeTokens &tokens = current_theme_tokens();
  switch ((letters == ComponentLetters::Range) ? kMaxComponents : index) {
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

/// How one lettered field is laid out: `count` segments across `width`
/// pixels from `origin`, equal but for the pixel a share leaves over, each
/// with its letter `margin` pixels in, where it is `lettered`, and its
/// value past the first `inset` pixels.
struct LetteredLayout final {
  ImVec2 origin{};
  float width = 0.0F;
  float height = 0.0F;
  float margin = 0.0F;
  float inset = 0.0F;
  int count = 0;
  bool lettered = true;

  /// Where segment `index` starts; for `count`, where the field ends.
  float edge(int index) const noexcept {
    return origin.x + std::floor((width * static_cast<float>(index)) /
                                 static_cast<float>(count));
  }
};

/// The room between a segment's edge and its letter.
float letter_margin() noexcept {
  return std::round(ImGui::GetStyle().FramePadding.x * 0.6F);
}

/// The room before a segment's value: the frame's inner margin, the
/// widest of the field's letters, and a gap.
float letter_inset(int count, ComponentLetters letters) noexcept {
  const ImGuiStyle &style = ImGui::GetStyle();
  push_title_font(kLetterScale);
  float widest = 0.0F;
  for (int i = 0; i < count; ++i) {
    widest =
        std::max(widest, ImGui::CalcTextSize(component_letter(letters, i)).x);
  }
  pop_title_font();
  return std::round(letter_margin() + widest + (style.FramePadding.x * 0.5F));
}

/// The narrowest a field of `count` segments reads at: each holds its
/// letter and `sample`, a typical value as the field formats it.
float lettered_min_width(int count, ComponentLetters letters,
                         const char *sample) noexcept {
  const float each = letter_inset(count, letters) +
                     ImGui::CalcTextSize(sample).x +
                     (ImGui::GetStyle().FramePadding.x * 0.5F);
  return std::ceil(each) * static_cast<float>(count);
}

/// Lays a field of `count` segments out across the row's value, never
/// wider than it. Where the segments have no room for their letter beside
/// `least`, the letters go first: a value short of a digit is a wrong
/// value, while a segment's place still says which component it is.
LetteredLayout lettered_layout(int count, ComponentLetters letters,
                               const char *least) noexcept {
  LetteredLayout layout{};
  layout.origin = ImGui::GetCursorScreenPos();
  layout.height = ImGui::GetFrameHeight();
  layout.margin = letter_margin();
  layout.count = count;
  layout.width = std::max(ImGui::CalcItemWidth(), static_cast<float>(count));
  layout.lettered = layout.width >= lettered_min_width(count, letters, least);
  layout.inset = layout.lettered
                     ? letter_inset(count, letters)
                     : std::round(ImGui::GetStyle().FramePadding.x * 0.5F);
  return layout;
}

/// The joined frame behind every segment, with a hairline between
/// segments: the segments' own frames are clear, so only a hovered or
/// active one shows its own.
void draw_joined_frame(const LetteredLayout &layout) noexcept {
  ImDrawList *list = ImGui::GetWindowDrawList();
  const ImVec2 max(layout.edge(layout.count), layout.origin.y + layout.height);
  list->AddRectFilled(layout.origin, max, ImGui::GetColorU32(ImGuiCol_FrameBg),
                      ImGui::GetStyle().FrameRounding);
  const ImU32 hairline = theme_color_u32(current_theme_tokens().hairline);
  for (int i = 1; i < layout.count; ++i) {
    const float x = layout.edge(i);
    list->AddLine(ImVec2(x, layout.origin.y + 1.0F),
                  ImVec2(x, max.y - 1.0F), hairline);
  }
}

/// Draws segment `index`'s letter over its frame, so a hovered segment's
/// fill never hides it; one with no room for its letter says it on hover.
void draw_letter(const LetteredLayout &layout, int index,
                 ComponentLetters letters) noexcept {
  if (!layout.lettered) {
    show_item_tooltip("%s", component_letter(letters, index));
    return;
  }
  const float x = layout.edge(index) + layout.margin;
  push_title_font(kLetterScale);
  const float y =
      layout.origin.y + std::round((layout.height - ImGui::GetFontSize()) * 0.5F);
  ImGui::GetWindowDrawList()->AddText(ImVec2(x, y),
                                      component_ink(letters, index),
                                      component_letter(letters, index));
  pop_title_font();
}

/// Draws `count` components as one lettered field on `label`'s property
/// row, with the room `samples` ask for: `draw(index)` draws component
/// `index`'s widget, which fills its segment, its frame's padding clear of
/// the letter.
template <typename DrawFn>
bool draw_lettered(const char *label, int count, ComponentLetters letters,
                   const ValueSamples &samples, DrawFn draw) noexcept {
  const int components = std::clamp(count, 1, kMaxComponents);
  begin_property(label, lettered_min_width(components, letters, samples.usual));
  cap_value_width(kSegmentWidth * static_cast<float>(components));
  const LetteredLayout layout =
      lettered_layout(components, letters, samples.least);
  draw_joined_frame(layout);
  ImGui::BeginGroup();
  ImGui::PushStyleColor(ImGuiCol_FrameBg, IM_COL32(0, 0, 0, 0));
  ImGui::PushStyleVar(ImGuiStyleVar_FramePadding,
                      ImVec2(layout.inset, ImGui::GetStyle().FramePadding.y));
  bool changed = false;
  for (int i = 0; i < components; ++i) {
    ImGui::PushID(i);
    ImGui::SetCursorScreenPos(ImVec2(layout.edge(i), layout.origin.y));
    ImGui::SetNextItemWidth(layout.edge(i + 1) - layout.edge(i));
    ImGui::LogText("%s ", component_letter(letters, i));
    changed = draw(i) || changed;
    draw_letter(layout, i, letters);
    ImGui::PopID();
  }
  ImGui::PopStyleVar();
  ImGui::PopStyleColor();
  ImGui::EndGroup();
  end_property();
  return changed;
}

/// One colour channel as an 8-bit code of its sRGB encoding, committed
/// like inspector_drag_float; `open` leaves an HDR channel unbounded.
bool draw_channel_code(float *encoded, bool open) noexcept {
  auto code =
      static_cast<std::int32_t>(std::lround(std::max(*encoded, 0.0F) * 255.0F));
  if (!drag_scalar("##code", ImGuiDataType_S32, &code,
                   ScalarDrag<std::int32_t>{1.0F, 0, open ? 0 : 255})) {
    return false;
  }
  *encoded = static_cast<float>(code) / 255.0F;
  return true;
}

/// The edge of a swatch showing `color`, an sRGB colour: a line to see
/// where one that is close to its card's own ends, else a quiet one.
ThemeColor swatch_edge(const float *color) noexcept {
  ThemeColor shown = 0U;
  for (int i = 0; i < 3; ++i) {
    const float channel = std::clamp(color[i], 0.0F, 1.0F) * 255.0F;
    shown = (shown << 8U) | static_cast<ThemeColor>(std::lround(channel));
  }
  const ThemeTokens &t = current_theme_tokens();
  // A graphic is told from what it lies on at 3:1, WCAG's bound.
  constexpr float kSeenContrast = 3.0F;
  return (contrast_ratio((shown << 8U) | 0xFFU, t.raised) < kSeenContrast)
             ? t.textTertiary
             : t.control;
}

/// The colour's swatch: its picker opens on a click. The channel fields
/// beside it are the keyboard's way in, so the swatch is left out of
/// keyboard navigation and Tab moves from channel to channel.
bool draw_color_swatch(float *shown, int channels, int flags) noexcept {
  const bool alpha = channels == 4;
  const float side = ImGui::GetFrameHeight();
  ImGui::PushItemFlag(ImGuiItemFlags_NoNav, true);
  // ImGui edges a swatch in the field colour.
  ImGui::PushStyleColor(ImGuiCol_FrameBg, theme_color_vec4(swatch_edge(shown)));
  const bool clicked = ImGui::ColorButton(
      "##swatch", ImVec4(shown[0], shown[1], shown[2], alpha ? shown[3] : 1.0F),
      (alpha ? ImGuiColorEditFlags_AlphaPreviewHalf
             : ImGuiColorEditFlags_NoAlpha) |
          ImGuiColorEditFlags_NoDragDrop,
      ImVec2(side, side));
  ImGui::PopStyleColor();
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
  const float swatch =
      ImGui::GetFrameHeight() + ImGui::GetStyle().ItemInnerSpacing.x;
  begin_property(label,
                 swatch + lettered_min_width(channels, ComponentLetters::Rgba,
                                             asFloats ? kVectorSamples.usual
                                                      : kChannelSamples.usual));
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
    edited =
        draw_lettered("##channels", channels, ComponentLetters::Rgba,
                      kChannelSamples,
                      [&](int i) noexcept {
                        return draw_channel_code(&shown[i], open && (i < 3));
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

bool inspector_drag_float(const char *label, float *value, float speed,
                          float min, float max, const char *format) noexcept {
  const float pace =
      (speed > 0.0F) ? speed : speed_for(static_cast<double>(*value));
  return drag_scalar(label, ImGuiDataType_Float, value,
                     ScalarDrag<float>{pace, min, max, format});
}

bool inspector_drag_int(const char *label, std::int32_t *value) noexcept {
  return drag_scalar(
      label, ImGuiDataType_S32, value,
      whole_number_drag(*value, std::numeric_limits<std::int32_t>::min()));
}

bool inspector_drag_uint(const char *label, std::uint32_t *value) noexcept {
  return drag_scalar(label, ImGuiDataType_U32, value,
                     whole_number_drag<std::uint32_t>(*value, 0U));
}

bool inspector_saved_float(const char *label, float *value,
                           const DragRange &range,
                           const char *format) noexcept {
  return drag_scalar(
      label, ImGuiDataType_Float, value,
      ScalarDrag<float>{range.speed, range.min, range.max, format, false});
}

bool inspector_saved_index(const char *label, std::int32_t *value) noexcept {
  ScalarDrag<std::int32_t> drag = whole_number_drag<std::int32_t>(*value, 0);
  drag.live = false;
  return drag_scalar(label, ImGuiDataType_S32, value, drag);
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
  list->AddCircleFilled(ImVec2(x, y), knob, ImGui::GetColorU32(IM_COL32_WHITE));
  list->AddCircle(ImVec2(x, y), knob, theme_color_u32(tokens.textTertiary), 0,
                  editor_px(1.0F));
  return result;
}

/// How wide a slider with its box is in a row wider than a panel's.
constexpr float kSliderWidth = 320.0F;

/// Starts `label`'s property row for a slider: the row's value is capped
/// before the group opens, inside which a row is measured from the group.
void begin_slider_row(const char *label) noexcept {
  begin_property(label);
  cap_value_width(kSliderWidth);
  ImGui::BeginGroup();
}

/// Ends the row begin_slider_row started, its track and box one item.
void end_slider_row() noexcept {
  ImGui::EndGroup();
  end_property();
}

/// A slider's track across the row, leaving the end of it to a box with
/// the value, which is drawn next.
bool slider_track_and_box(float *value, float min, float max) noexcept {
  const float width = ImGui::CalcItemWidth();
  const float gap = ImGui::GetStyle().ItemInnerSpacing.x;
  const float box = std::min(editor_px(64.0F), width * 0.4F);
  const bool slid = slider_track(value, min, max, width - box - gap);
  ImGui::SameLine(0.0F, gap);
  ImGui::SetNextItemWidth(box);
  return slid;
}

} // namespace

bool inspector_slider_int(const char *label, std::int32_t *value,
                          std::int32_t min, std::int32_t max,
                          const char *format) noexcept {
  begin_slider_row(label);
  const std::int32_t before = *value;
  const auto lowest = static_cast<float>(min);
  const auto highest = static_cast<float>(max);
  auto shown = static_cast<float>(before);
  if (slider_track_and_box(&shown, lowest, highest)) {
    *value = static_cast<std::int32_t>(std::lround(shown));
  }
  if (drag_scalar(
          "##box", ImGuiDataType_S32, value,
          ScalarDrag<std::int32_t>{std::max((highest - lowest) / 200.0F, 0.05F),
                                   min, max, format})) {
    // ImGui holds a scrub to the ends, and not what is typed.
    *value = std::clamp(*value, min, max);
  }
  end_slider_row();
  return *value != before;
}

bool inspector_slider_float(const char *label, float *value, float min,
                            float max, const char *format) noexcept {
  begin_slider_row(label);
  const bool slid = slider_track_and_box(value, min, max);
  const bool typed = inspector_drag_float("##box", value, (max - min) / 200.0F,
                                          min, max, format);
  end_slider_row();
  return slid || typed;
}

bool inspector_combo(const char *label, int *index, const char *const *names,
                     int count) noexcept {
  begin_property(label);
  cap_value_width(kChoiceWidth);
  const bool changed = combo(kPropertyValueId, index, names, count);
  end_property();
  return changed;
}

bool inspector_drag_floats(const char *label, float *values, int count,
                           ComponentLetters letters, const DragRange &range,
                           const char *format) noexcept {
  return draw_lettered(
      label, count, letters, kVectorSamples, [&](int i) noexcept {
        return inspector_drag_float("##component", &values[i], range.speed,
                                    range.min, range.max, format);
      });
}

bool inspector_drag_float3(const char *label, float *values, float speed,
                           float min, float max, const char *format) noexcept {
  return inspector_drag_floats(label, values, 3, ComponentLetters::Xyzw,
                               DragRange{speed, min, max}, format);
}

bool inspector_linear_color3(const char *label, float *linear,
                             int flags) noexcept {
  return linear_color_field(label, linear, 3, flags);
}

bool inspector_linear_color4(const char *label, float *linear,
                             int flags) noexcept {
  return linear_color_field(label, linear, 4, flags);
}

bool inspector_input_float(const char *label, float *value) noexcept {
  return inspector_drag_float(label, value);
}

bool inspector_input_int(const char *label, std::int32_t *value) noexcept {
  return inspector_drag_int(label, value);
}

bool inspector_input_uint(const char *label, std::uint32_t *value) noexcept {
  return inspector_drag_uint(label, value);
}

bool inspector_input_floats(const char *label, float *values, int count,
                            ComponentLetters letters) noexcept {
  return inspector_drag_floats(label, values, count, letters, DragRange{});
}

bool inspector_slider_float3(const char *label, float *values, float min,
                             float max, const char *format) noexcept {
  return inspector_drag_floats(label, values, 3, ComponentLetters::Xyzw,
                               DragRange{(max - min) / 200.0F, min, max},
                               format);
}

} // namespace engine::editor
