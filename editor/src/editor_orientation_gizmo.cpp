// Implements the Scene view's orientation gizmo declared in
// editor_orientation_gizmo.h: the axis ends from the editor camera's
// basis, their drawing in depth order, the click that turns the camera to
// an axis, and the centre that switches its projection.

#include "editor_orientation_gizmo.h"

#include "editor_facet_controls.h"
#include "editor_facet_tooltip.h"
#include "editor_session.h"
#include "editor_theme.h"

#include <algorithm>
#include <cmath>

namespace engine::editor {

namespace {

constexpr float kHalfPi = 1.5707964F;
constexpr float kPi = 3.1415927F;

/// The camera's view basis: `forward` from the eye to the target, `right`
/// and `up` across the screen, as editor_camera_state builds its view
/// (world +Y up, so the view never rolls).
struct ViewBasis final {
  float forward[3] = {};
  float right[3] = {};
  float up[3] = {};
};

ViewBasis view_basis(const EditorCamera &camera) noexcept {
  const float cosPitch = std::cos(camera.pitch);
  // The eye sits at target + distance * (cos p sin y, sin p, cos p cos y).
  ViewBasis basis{};
  basis.forward[0] = -cosPitch * std::sin(camera.yaw);
  basis.forward[1] = -std::sin(camera.pitch);
  basis.forward[2] = -cosPitch * std::cos(camera.yaw);
  // right = forward x (0, 1, 0), normalised.
  const float rx = -basis.forward[2];
  const float rz = basis.forward[0];
  const float length = std::sqrt((rx * rx) + (rz * rz));
  basis.right[0] = (length > 0.0F) ? rx / length : 1.0F;
  basis.right[2] = (length > 0.0F) ? rz / length : 0.0F;
  // up = right x forward.
  basis.up[0] = (basis.right[1] * basis.forward[2]) -
                (basis.right[2] * basis.forward[1]);
  basis.up[1] = (basis.right[2] * basis.forward[0]) -
                (basis.right[0] * basis.forward[2]);
  basis.up[2] = (basis.right[0] * basis.forward[1]) -
                (basis.right[1] * basis.forward[0]);
  return basis;
}

ThemeColor axis_colour(std::uint8_t axis) noexcept {
  const ThemeTokens &tokens = current_theme_tokens();
  switch (axis) {
  case 0U:
    return tokens.axisX;
  case 1U:
    return tokens.axisY;
  default:
    return tokens.axisZ;
  }
}

/// Black or white, whichever reads better on `fill`.
ThemeColor letter_colour(ThemeColor fill) noexcept {
  constexpr ThemeColor kBlack = 0x000000FFU;
  constexpr ThemeColor kWhite = 0xFFFFFFFFU;
  return (contrast_ratio(kBlack, fill) > contrast_ratio(kWhite, fill)) ? kBlack
                                                                       : kWhite;
}

/// `colour` with its alpha scaled by `scale`.
ImU32 faded(ImU32 colour, float scale) noexcept {
  const auto alpha = static_cast<float>((colour >> IM_COL32_A_SHIFT) & 0xFFU);
  return (colour & ~IM_COL32_A_MASK) |
         (static_cast<ImU32>(alpha * scale) << IM_COL32_A_SHIFT);
}

/// The arm whose end is within `reach` of `point`, nearest the viewer
/// first; nullptr when none is.
const OrientationArm *arm_at(const std::array<OrientationArm, 6> &arms,
                             ImVec2 centre, float length, float reach,
                             ImVec2 point) noexcept {
  for (auto it = arms.rbegin(); it != arms.rend(); ++it) {
    const float dx = (centre.x + (it->x * length)) - point.x;
    const float dy = (centre.y + (it->y * length)) - point.y;
    if (((dx * dx) + (dy * dy)) <= (reach * reach)) {
      return &*it;
    }
  }
  return nullptr;
}

/// Draws one arm: a line and a lettered disc for a positive end, a faint
/// disc for a negative one, a ring round the hovered end.
void draw_arm(ImDrawList *list, const OrientationArm &arm, ImVec2 centre,
              float length, float knob, bool hovered) noexcept {
  const ImVec2 tip(centre.x + (arm.x * length), centre.y + (arm.y * length));
  const ThemeColor tone = axis_colour(arm.axis);
  const ImU32 colour = theme_color_u32(tone);
  if (arm.positive) {
    list->AddLine(centre, tip, colour, editor_px(2.0F));
    list->AddCircleFilled(tip, knob, colour);
    const char letter = "XYZ"[arm.axis];
    push_title_font(0.8F);
    const ImVec2 size = ImGui::CalcTextSize(&letter, &letter + 1);
    list->AddText(ImVec2(tip.x - (size.x * 0.5F), tip.y - (size.y * 0.5F)),
                  theme_color_u32(letter_colour(tone)), &letter, &letter + 1);
    pop_title_font();
  } else {
    list->AddCircleFilled(tip, knob * 0.7F, faded(colour, 0.55F));
  }
  if (hovered) {
    list->AddCircle(tip, knob + editor_px(2.0F),
                    theme_color_u32(current_theme_tokens().text), 0,
                    editor_px(1.5F));
  }
}

/// The centre's mark: a ring when the view is orthographic, a disc when
/// it is perspective, outlined while hovered.
void draw_centre(ImDrawList *list, ImVec2 centre, float reach,
                 bool orthographic, bool hovered) noexcept {
  const ThemeTokens &tokens = current_theme_tokens();
  const ImU32 colour = faded(theme_color_u32(tokens.text), 0.6F);
  const float mark = reach * 0.55F;
  if (orthographic) {
    list->AddRect(ImVec2(centre.x - mark, centre.y - mark),
                  ImVec2(centre.x + mark, centre.y + mark), colour, 0.0F, 0,
                  editor_px(1.5F));
  } else {
    list->AddCircleFilled(centre, mark, colour);
  }
  if (hovered) {
    list->AddCircle(centre, reach, theme_color_u32(tokens.text), 0,
                    editor_px(1.5F));
  }
}

} // namespace

std::array<OrientationArm, 6> orientation_arms(
    const EditorCamera &camera) noexcept {
  const ViewBasis basis = view_basis(camera);
  std::array<OrientationArm, 6> arms{};
  for (std::uint8_t axis = 0U; axis < 3U; ++axis) {
    for (int side = 0; side < 2; ++side) {
      const float sign = (side == 0) ? 1.0F : -1.0F;
      OrientationArm &arm = arms[(axis * 2U) + static_cast<std::uint8_t>(side)];
      arm.axis = axis;
      arm.positive = side == 0;
      arm.x = sign * basis.right[axis];
      arm.y = -sign * basis.up[axis];
      arm.depth = sign * basis.forward[axis];
    }
  }
  std::sort(arms.begin(), arms.end(),
            [](const OrientationArm &a, const OrientationArm &b) noexcept {
              return a.depth > b.depth;
            });
  return arms;
}

void look_from_axis(EditorCamera &camera, std::uint8_t axis,
                    bool positive) noexcept {
  switch (axis) {
  case 0U:
    camera.yaw = positive ? kHalfPi : -kHalfPi;
    camera.pitch = 0.0F;
    break;
  case 1U:
    camera.pitch = positive ? EditorCamera::kMaxPitch : EditorCamera::kMinPitch;
    break;
  default:
    camera.yaw = positive ? 0.0F : kPi;
    camera.pitch = 0.0F;
    break;
  }
}

bool draw_orientation_gizmo(EditorCamera &camera, ImVec2 centre,
                            float radius) noexcept {
  const ThemeTokens &tokens = current_theme_tokens();
  ImDrawList *list = ImGui::GetWindowDrawList();
  list->AddCircleFilled(centre, radius, theme_color_u32(tokens.glass));
  list->AddCircle(centre, radius, theme_color_u32(tokens.glassBorder), 0,
                  editor_px(1.0F));
  ImGui::SetCursorScreenPos(ImVec2(centre.x - radius, centre.y - radius));
  const bool clicked = ImGui::InvisibleButton(
      "##orientation_gizmo", ImVec2(radius * 2.0F, radius * 2.0F));
  const bool hovered = ImGui::IsItemHovered();

  const std::array<OrientationArm, 6> arms = orientation_arms(camera);
  const float knob = radius * 0.22F;
  const float length = radius - knob - editor_px(3.0F);
  const ImVec2 mouse = ImGui::GetIO().MousePos;
  const OrientationArm *under =
      hovered ? arm_at(arms, centre, length, knob + editor_px(2.0F), mouse)
              : nullptr;
  // The centre answers only where no axis end lies over it.
  const float dx = mouse.x - centre.x;
  const float dy = mouse.y - centre.y;
  const bool onCentre = hovered && (under == nullptr) &&
                        (((dx * dx) + (dy * dy)) <= (knob * knob));
  draw_centre(list, centre, knob, camera.orthographic, onCentre);
  for (const OrientationArm &arm : arms) {
    draw_arm(list, arm, centre, length, knob, &arm == under);
  }
  if (under != nullptr) {
    show_tooltip("View from %s%c", under->positive ? "+" : "-",
                 "XYZ"[under->axis]);
  } else if (onCentre) {
    show_tooltip(camera.orthographic ? "Orthographic; click for perspective"
                                     : "Perspective; click for orthographic");
  }
  if (clicked && (under != nullptr)) {
    look_from_axis(camera, under->axis, under->positive);
    return true;
  }
  return clicked && onCentre &&
         set_editor_camera_orthographic(camera, !camera.orthographic);
}

} // namespace engine::editor
