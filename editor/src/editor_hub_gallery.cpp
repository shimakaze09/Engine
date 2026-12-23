// Implements what the project hub's pages are drawn from: the table of
// shipped templates, the pictures cards show, painted with ImGui's draw
// list in fixed colours so a picture reads the same in either theme, as a
// photo on a card would, the card itself, a project's badge, and a page's
// title and notice.

#include "editor_hub_gallery.h"

#include "imgui_internal.h"

#include <algorithm>
#include <array>
#include <cmath>
#include <numbers>

#include "engine/core/hash.h"

#include "editor_facet_controls.h"
#include "editor_recent_projects.h"
#include "editor_session.h"
#include "editor_theme.h"

namespace engine::editor {

namespace {

constexpr std::array kEmptyItems{
    TemplateItem{Symbol::Camera, "Main Camera", "Looking at the origin"},
    TemplateItem{Symbol::Sun, "Directional Light", "The sun"},
};

constexpr std::array kTemplates{
    ProjectTemplate{"templates~/empty_project", "Empty 3D",
                    "A camera and a sun.",
                    "A scene with a camera and a sun, ready for the "
                    "entities and scripts of your game.",
                    "Starter", HubPicture::Empty3D,
                    std::span<const TemplateItem>(kEmptyItems)},
};

/// The rectangle a picture fills and which of its corners round.
struct PictureFrame final {
  ImDrawList *list = nullptr;
  ImVec2 min{};
  ImVec2 max{};
  float rounding = 0.0F;
  ImDrawFlags corners = ImDrawFlags_RoundCornersAll;

  [[nodiscard]] float width() const noexcept { return max.x - min.x; }
  [[nodiscard]] float height() const noexcept { return max.y - min.y; }
  /// The point `u` across and `v` down the picture, each 0 to 1.
  [[nodiscard]] ImVec2 at(float u, float v) const noexcept {
    return ImVec2(min.x + (u * width()), min.y + (v * height()));
  }
};

/// A vertical gradient from `top` to `bottom` over the picture's rows from
/// `fromV` to `toV`, taking the picture's rounded corners it reaches.
void paint_band(const PictureFrame &frame, float fromV, float toV, ImU32 top,
                ImU32 bottom) noexcept {
  const ImVec2 bandMin = frame.at(0.0F, fromV);
  const ImVec2 bandMax = frame.at(1.0F, toV);
  ImDrawFlags corners = 0;
  if (fromV <= 0.0F) {
    corners |= frame.corners & ImDrawFlags_RoundCornersTop;
  }
  if (toV >= 1.0F) {
    corners |= frame.corners & ImDrawFlags_RoundCornersBottom;
  }
  // ImGui reads no corner flag as every corner, so none is said outright.
  if (corners == 0) {
    corners = ImDrawFlags_RoundCornersNone;
  }
  const int start = frame.list->VtxBuffer.Size;
  frame.list->AddRectFilled(bandMin, bandMax, IM_COL32_WHITE, frame.rounding,
                            corners);
  ImGui::ShadeVertsLinearColorGradientKeepAlpha(
      frame.list, start, frame.list->VtxBuffer.Size, bandMin,
      ImVec2(bandMin.x, bandMax.y), top, bottom);
}

/// The ground's grid below `horizonV`, its long lines running to a point
/// above the horizon and its cross lines closing in on it, as a
/// perspective floor does.
void paint_grid(const PictureFrame &frame, float horizonV) noexcept {
  constexpr ImU32 kLine = IM_COL32(255, 255, 255, 30);
  const float horizon = frame.at(0.0F, horizonV).y;
  const ImVec2 vanish = frame.at(0.5F, horizonV - 0.5F);
  const float reach = (frame.max.y - horizon) / (frame.max.y - vanish.y);
  constexpr int kLongLines = 7;
  for (int i = -kLongLines; i <= kLongLines; ++i) {
    const float x = vanish.x + (static_cast<float>(i) * frame.width() * 0.16F);
    frame.list->AddLine(ImVec2(x, frame.max.y),
                        ImVec2(x + ((vanish.x - x) * reach), horizon), kLine);
  }
  constexpr int kCrossLines = 6;
  for (int k = 1; k <= kCrossLines; ++k) {
    const float depth = static_cast<float>(k) / kCrossLines;
    const float y = horizon + ((frame.max.y - horizon) * depth * depth);
    frame.list->AddLine(ImVec2(frame.min.x, y), ImVec2(frame.max.x, y), kLine);
  }
}

/// A cube standing on `base`, `side` from its centre to a corner, lit
/// from above and the left.
void paint_cube(ImDrawList *list, ImVec2 base, float side) noexcept {
  const float across = side * 0.87F;
  const ImVec2 centre(base.x, base.y - side);
  const ImVec2 top(base.x, base.y - (side * 2.0F));
  const ImVec2 left(base.x - across, base.y - (side * 1.5F));
  const ImVec2 right(base.x + across, base.y - (side * 1.5F));
  const ImVec2 leftLow(base.x - across, base.y - (side * 0.5F));
  const ImVec2 rightLow(base.x + across, base.y - (side * 0.5F));
  list->AddEllipseFilled(ImVec2(base.x, base.y - (side * 0.1F)),
                         ImVec2(side * 1.2F, side * 0.3F),
                         IM_COL32(0, 0, 0, 60));
  const std::array topFace{top, right, centre, left};
  const std::array leftFace{left, centre, base, leftLow};
  const std::array rightFace{centre, right, rightLow, base};
  list->AddConvexPolyFilled(topFace.data(), 4, IM_COL32(236, 238, 242, 255));
  list->AddConvexPolyFilled(leftFace.data(), 4, IM_COL32(190, 195, 205, 255));
  list->AddConvexPolyFilled(rightFace.data(), 4, IM_COL32(155, 161, 173, 255));
}

/// A cube on a grid under a sun: the Empty 3D template's scene.
void paint_empty_3d(const PictureFrame &frame) noexcept {
  constexpr float kHorizon = 0.52F;
  paint_band(frame, 0.0F, kHorizon, IM_COL32(52, 60, 80, 255),
             IM_COL32(128, 138, 158, 255));
  paint_band(frame, kHorizon, 1.0F, IM_COL32(70, 74, 82, 255),
             IM_COL32(40, 42, 47, 255));
  frame.list->PushClipRect(frame.min, frame.max, true);
  paint_grid(frame, kHorizon);
  frame.list->PopClipRect();
  frame.list->AddCircleFilled(frame.at(0.8F, 0.2F), frame.height() * 0.08F,
                              IM_COL32(250, 220, 120, 255));
  paint_cube(frame.list, frame.at(0.5F, 0.74F), frame.height() * 0.14F);
}

/// A palm on the island from `foot`, `size` tall: a leaning trunk and
/// fronds arching out from its top.
void paint_palm(ImDrawList *list, ImVec2 foot, float size) noexcept {
  constexpr ImU32 kTrunk = IM_COL32(122, 90, 58, 255);
  constexpr ImU32 kFrond = IM_COL32(58, 128, 64, 255);
  const ImVec2 crown(foot.x + (size * 0.18F), foot.y - size);
  list->AddBezierQuadratic(foot, ImVec2(foot.x - (size * 0.05F), foot.y - (size * 0.6F)),
                           crown, kTrunk, size * 0.09F);
  constexpr std::array kAngles{200.0F, 235.0F, 280.0F, 320.0F, 350.0F};
  for (const float degrees : kAngles) {
    const float radians = degrees * (std::numbers::pi_v<float> / 180.0F);
    const ImVec2 out(std::cos(radians), std::sin(radians));
    const ImVec2 mid(crown.x + (out.x * size * 0.35F),
                     crown.y + (out.y * size * 0.35F) - (size * 0.12F));
    const ImVec2 tip(crown.x + (out.x * size * 0.6F),
                     crown.y + (out.y * size * 0.4F) + (size * 0.12F));
    list->AddBezierQuadratic(crown, mid, tip, kFrond, size * 0.08F);
  }
}

/// An island with a palm in a sunset sea: the island sample's scene.
void paint_island(const PictureFrame &frame) noexcept {
  constexpr float kHorizon = 0.6F;
  paint_band(frame, 0.0F, kHorizon, IM_COL32(70, 84, 130, 255),
             IM_COL32(242, 178, 122, 255));
  frame.list->AddCircleFilled(frame.at(0.7F, kHorizon), frame.height() * 0.12F,
                              IM_COL32(255, 214, 150, 255));
  paint_band(frame, kHorizon, 1.0F, IM_COL32(46, 111, 142, 255),
             IM_COL32(24, 70, 96, 255));
  const ImVec2 island = frame.at(0.45F, 0.74F);
  frame.list->AddEllipseFilled(
      island, ImVec2(frame.width() * 0.26F, frame.height() * 0.08F),
      IM_COL32(233, 211, 160, 255));
  frame.list->AddEllipseFilled(
      ImVec2(island.x, island.y - (frame.height() * 0.025F)),
      ImVec2(frame.width() * 0.19F, frame.height() * 0.045F),
      IM_COL32(78, 154, 74, 255));
  paint_palm(frame.list, ImVec2(island.x - (frame.width() * 0.04F), island.y),
             frame.height() * 0.38F);
}

/// The room inside a card around its text.
float card_padding() noexcept { return editor_px(12.0F); }

float picture_height(float width) noexcept { return width * 0.52F; }

float chip_height() noexcept {
  return ImGui::GetTextLineHeight() + editor_px(4.0F);
}

/// The card's name, its summary under it and its tag's chip, from `at`,
/// wrapped at `right`.
void draw_card_text(const GalleryCard &card, ImVec2 at, float right) noexcept {
  const float gap = editor_px(4.0F);
  ImGui::SetCursorScreenPos(at);
  push_title_font();
  ImGui::TextUnformatted(card.name);
  pop_title_font();
  ImGui::SetCursorScreenPos(
      ImVec2(at.x, at.y + ImGui::GetTextLineHeight() + gap));
  ImGui::PushTextWrapPos(right - ImGui::GetWindowPos().x);
  ImGui::PushStyleColor(ImGuiCol_Text, theme_tone_color(ThemeTone::Secondary));
  ImGui::TextWrapped("%s", card.summary);
  ImGui::PopStyleColor();
  ImGui::PopTextWrapPos();
  const ImVec2 chip(at.x, at.y + (ImGui::GetTextLineHeight() * 3.0F) +
                              (gap * 3.0F));
  const ImVec2 size = ImGui::CalcTextSize(card.tag);
  const float inset = editor_px(6.0F);
  ImGui::GetWindowDrawList()->AddRectFilled(
      chip, ImVec2(chip.x + size.x + (inset * 2.0F), chip.y + chip_height()),
      theme_color_u32(current_theme_tokens().control), editor_px(4.0F));
  ImGui::SetCursorScreenPos(ImVec2(chip.x + inset, chip.y + editor_px(2.0F)));
  ImGui::TextDisabled("%s", card.tag);
}

/// The card's face: its fill, its picture, its outline, which is the
/// accent's ring and a check when it is selected.
void draw_card_face(const GalleryCard &card, ImVec2 min, ImVec2 max,
                    bool hovered) noexcept {
  const ThemeTokens &t = current_theme_tokens();
  const AccentColors accent = current_accent_colors();
  ImDrawList *list = ImGui::GetWindowDrawList();
  const float rounding = editor_px(10.0F);
  list->AddRectFilled(min, max, theme_color_u32(t.raised), rounding);
  draw_hub_picture(list, card.picture, min,
                   ImVec2(max.x, min.y + picture_height(max.x - min.x)),
                   rounding, ImDrawFlags_RoundCornersTop);
  const ThemeColor ring = card.selected ? accent.base
                          : hovered     ? t.hairlineStrong
                                        : t.hairline;
  list->AddRect(min, max, theme_color_u32(ring), rounding,
                ImDrawFlags_RoundCornersAll,
                card.selected ? editor_px(2.0F) : 1.0F);
  if (card.selected) {
    const float side = ImGui::GetFontSize() * 0.8F;
    const float pad = card_padding();
    ImGui::RenderCheckMark(
        list,
        ImVec2(max.x - pad - side,
               min.y + picture_height(max.x - min.x) + pad + editor_px(2.0F)),
        theme_color_u32(accent.text), side);
  }
}

/// A badge's colours, from its top left to its bottom right.
struct BadgeColors final {
  ThemeColor from = 0U;
  ThemeColor to = 0U;
};

/// The colours a project's name picks from. White letters keep the 3:1 a
/// large letter needs on the lighter end of each, and that end keeps 3:1
/// against either theme's panel.
constexpr std::array kBadgeColors{
    BadgeColors{0x7C78F5FFU, 0x4640CCFFU},
    BadgeColors{0x3E8AE6FFU, 0x1F56B8FFU},
    BadgeColors{0x17978FFFU, 0x0B625FFFU},
    BadgeColors{0x3B9A57FFU, 0x22673AFFU},
    BadgeColors{0xC77A17FFU, 0x8F4E0CFFU},
    BadgeColors{0xE0604AFFU, 0xA93624FFU},
    BadgeColors{0xDB5488FFU, 0x9C2C5CFFU},
    BadgeColors{0xA765DEFFU, 0x6B34A6FFU},
};

} // namespace

void draw_project_badge(ImDrawList *list, const char *name, bool quiet,
                        ImVec2 at, float side) noexcept {
  const ThemeTokens &t = current_theme_tokens();
  const BadgeColors chosen =
      quiet ? BadgeColors{t.control, t.control}
            : kBadgeColors[core::fnv1a_32(name) % kBadgeColors.size()];
  const ImVec2 max(at.x + side, at.y + side);
  const int first = list->VtxBuffer.Size;
  list->AddRectFilled(at, max, IM_COL32_WHITE, side * 0.225F);
  ImGui::ShadeVertsLinearColorGradientKeepAlpha(
      list, first, list->VtxBuffer.Size, at, max, theme_color_u32(chosen.from),
      theme_color_u32(chosen.to));
  char initials[16] = {};
  project_initials(name, initials, sizeof(initials));
  push_title_font((side * 0.42F) / ImGui::GetStyle().FontSizeBase);
  const ImVec2 size = ImGui::CalcTextSize(initials);
  list->AddText(ImVec2(std::round(at.x + ((side - size.x) * 0.5F)),
                       std::round(at.y + ((side - size.y) * 0.5F))),
                quiet ? theme_color_u32(t.textTertiary) : IM_COL32_WHITE,
                initials);
  pop_title_font();
}

void draw_hub_title(const char *title, const char *subtitle) noexcept {
  push_title_font(1.5F);
  ImGui::TextUnformatted(title);
  pop_title_font();
  if (subtitle != nullptr) {
    ImGui::PushStyleColor(ImGuiCol_Text,
                          theme_tone_color(ThemeTone::Secondary));
    ImGui::TextWrapped("%s", subtitle);
    ImGui::PopStyleColor();
  }
  ImGui::Dummy(ImVec2(0.0F, editor_px(10.0F)));
}

namespace {

/// Where a notice's text starts and how tall its box is.
struct NoticeLayout final {
  float pad = 0.0F;
  float textX = 0.0F;
  float height = 0.0F;
};

NoticeLayout notice_layout(const char *text, float width) noexcept {
  NoticeLayout layout{};
  layout.pad = editor_px(12.0F);
  layout.textX = layout.pad + ImGui::GetFontSize() + editor_px(10.0F);
  layout.height = ImGui::CalcTextSize(text, nullptr, false,
                                      width - layout.textX - layout.pad)
                      .y +
                  (layout.pad * 2.0F);
  return layout;
}

/// The room under a notice.
float notice_gap() noexcept { return editor_px(8.0F); }

} // namespace

float hub_notice_height(const char *text, float width) noexcept {
  return (text[0] == '\0') ? 0.0F
                           : (notice_layout(text, width).height + notice_gap() +
                              (ImGui::GetStyle().ItemSpacing.y * 2.0F));
}

void draw_hub_notice(const char *text) noexcept {
  if (text[0] == '\0') {
    return;
  }
  constexpr ThemeColor kRgb = 0xFFFFFF00U;
  constexpr ThemeColor kTint = 0x26U;
  const ThemeColor danger = current_theme_tokens().danger;
  const float glyph = ImGui::GetFontSize();
  const float width = ImGui::GetContentRegionAvail().x;
  const auto [pad, textX, height] = notice_layout(text, width);
  const ImVec2 min = ImGui::GetCursorScreenPos();
  ImDrawList *list = ImGui::GetWindowDrawList();
  list->AddRectFilled(min, ImVec2(min.x + width, min.y + height),
                      theme_color_u32((danger & kRgb) | kTint),
                      editor_px(10.0F));
  draw_symbol(list, Symbol::Error, ImVec2(min.x + pad, min.y + pad), glyph,
              theme_color_u32(danger));
  ImGui::SetCursorScreenPos(ImVec2(min.x + textX, min.y + pad));
  ImGui::PushTextWrapPos(ImGui::GetCursorPosX() + width - textX - pad);
  ImGui::TextUnformatted(text);
  ImGui::PopTextWrapPos();
  ImGui::SetCursorScreenPos(min);
  ImGui::Dummy(ImVec2(width, height));
  ImGui::Dummy(ImVec2(0.0F, notice_gap()));
}

std::span<const ProjectTemplate> project_templates() noexcept {
  return kTemplates;
}

void draw_hub_picture(ImDrawList *list, HubPicture picture, ImVec2 min,
                      ImVec2 max, float rounding,
                      ImDrawFlags corners) noexcept {
  const PictureFrame frame{list, min, max, rounding, corners};
  switch (picture) {
  case HubPicture::Island:
    paint_island(frame);
    break;
  case HubPicture::Empty3D:
  default:
    paint_empty_3d(frame);
    break;
  }
}

float gallery_card_height(float width) noexcept {
  const float line = ImGui::GetTextLineHeight();
  const float gap = editor_px(4.0F);
  return picture_height(width) + (card_padding() * 2.0F) + (line * 3.0F) +
         (gap * 3.0F) + chip_height();
}

CardClick gallery_card(const GalleryCard &card, float width) noexcept {
  const float height = gallery_card_height(width);
  const ImVec2 min = ImGui::GetCursorScreenPos();
  const ImVec2 max(min.x + width, min.y + height);
  const bool pressed = ImGui::InvisibleButton(card.id, ImVec2(width, height));
  const bool hovered = ImGui::IsItemHovered();
  const bool doubled =
      hovered && ImGui::IsMouseDoubleClicked(ImGuiMouseButton_Left);
  draw_card_face(card, min, max, hovered);
  const float pad = card_padding();
  draw_card_text(card, ImVec2(min.x + pad, min.y + picture_height(width) + pad),
                 max.x - pad);
  // The card's own extent, laid out again so the next item follows the
  // card rather than its last line of text.
  ImGui::SetCursorScreenPos(min);
  ImGui::Dummy(ImVec2(width, height));
  if (doubled) {
    return CardClick::Activate;
  }
  return pressed ? CardClick::Select : CardClick::None;
}

} // namespace engine::editor
