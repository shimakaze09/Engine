// Implements the Post Profile Editor panel declared in
// editor_panels_post_profile.h: the window every asset editor shares, over
// the profile's fields, a card for each thing it does to the picture: the
// display transform with its exposure (and the stops it amounts to), the
// grading LUT with the grade's strength, the depth of field and the motion
// blur. Every frame's edits go through clamp_post_profile, so the buffer is
// always a profile the runtime accepts; the decisions are the value
// document's (editor_value_document.h).

#include "editor_panels_post_profile.h"

#include <cmath>
#include <iterator>

#if defined(__clang__) && (defined(__x86_64__) || defined(__i386__)) &&        \
    !defined(__PRFCHWINTRIN_H)
#define __PRFCHWINTRIN_H // NOLINT(bugprone-reserved-identifier)
#endif

#include "imgui.h"

#include "editor_facet_controls.h"
#include "editor_facet_properties.h"
#include "editor_inspector_widgets.h"
#include "editor_panels_asset_document.h"
#include "editor_post_profile_edit.h"
#include "editor_reference_pickers.h"
#include "editor_session.h"
#include "editor_theme.h"
#include "engine/runtime/editor_asset_service.h"

namespace engine::editor {

namespace {

namespace rt = engine::runtime;

constexpr AssetEditorWindow kWindow{
    "Post Profile Editor", ImVec2(400.0F, 560.0F),
    "Cameras use the saved file, from the next Play."};

// In renderer::TonemapOperator's value order.
constexpr const char *kTonemapNames[] = {"Reinhard", "ACES", "Uncharted 2",
                                         "Neutral"};
static_assert(std::size(kTonemapNames) == renderer::kTonemapOperatorCount,
              "every tonemap operator needs a label");

/// The display transform and the exposure ahead of it; true when one
/// changed this frame.
bool draw_tonemap(rt::PostProfile &profile) noexcept {
  int tonemap = static_cast<int>(profile.tonemap);
  bool changed = inspector_combo("Tonemap", &tonemap, kTonemapNames,
                                 static_cast<int>(std::size(kTonemapNames)));
  explain_row("How the scene's light, which has no limit, is fitted to what "
              "a screen shows.");
  profile.tonemap = static_cast<renderer::TonemapOperator>(tonemap);
  changed |=
      inspector_drag_float("Exposure", &profile.exposure, 0.01F,
                           rt::kMinPostExposure, rt::kMaxPostExposure, "%.3f");
  explain_row("How bright the picture is: 1 leaves it as it is, 2 doubles "
              "its light.");
  begin_value_row("##stops");
  ImGui::SetCursorPosX(ImGui::GetCursorPosX() +
                       ImGui::GetStyle().FramePadding.x);
  ImGui::TextColored(theme_tone_color(ThemeTone::Tertiary), "%+.2f stops",
                     std::log2(profile.exposure));
  end_property();
  return changed;
}

/// The grading LUT and how much of its grade shows; true when one changed
/// this frame.
bool draw_grading(rt::PostProfile &profile) noexcept {
  std::uint64_t lutId = runtime::editor_asset_id(profile.gradingLut);
  bool changed =
      draw_asset_reference_picker("Grading LUT", content::AssetTypeTag::Texture,
                                  &lutId, &profile.gradingLut);
  explain_row("A strip of N cells of N x N pixels, as Unity and Unreal "
              "export it; None leaves the colors as they are.");
  const bool grades = core::asset_ref_is_valid(profile.gradingLut);
  ImGui::BeginDisabled(!grades);
  changed |= inspector_slider_float("Strength", &profile.gradingStrength, 0.0F,
                                    1.0F, "%.2f");
  ImGui::EndDisabled();
  explain_row("How much of the grade shows.",
              grades ? nullptr : "To use it, choose a Grading LUT.");
  return changed;
}

/// The lens's fields: on or off, then its focus distance, aperture and
/// focal length; true when one changed this frame.
bool draw_depth_of_field(renderer::DepthOfField &dof) noexcept {
  bool changed = switch_row("Depth of Field", &dof.enabled);
  explain_row("Blurs what is out of focus, as a camera's lens does.");
  const char *why =
      dof.enabled ? nullptr : "To use it, turn on Depth of Field.";
  ImGui::BeginDisabled(!dof.enabled);
  changed |= inspector_drag_float("Focus Distance", &dof.focusDistance, 0.05F,
                                  0.1F, 10000.0F, "%.2f m");
  explain_row("How far from the camera things are sharp.", why);
  changed |= inspector_drag_float("Aperture", &dof.fStop, 0.05F, 0.7F, 64.0F,
                                  "f/%.1f");
  explain_row("How wide the lens opens: a lower number blurs more.", why);
  changed |= inspector_drag_float("Focal Length", &dof.focalLength, 0.5F,
                                  1.0F, 1000.0F, "%.0f mm");
  explain_row("How long the lens is: a longer one blurs more.", why);
  ImGui::EndDisabled();
  return changed;
}

/// The shutter's fields: on or off, then its shutter share and longest
/// smear; true when one changed this frame.
bool draw_motion_blur(renderer::MotionBlur &blur) noexcept {
  bool changed = switch_row("Motion Blur", &blur.enabled);
  explain_row("Smears what moves, as an open shutter does.");
  const char *why = blur.enabled ? nullptr : "To use it, turn on Motion Blur.";
  ImGui::BeginDisabled(!blur.enabled);
  changed |=
      inspector_slider_float("Shutter", &blur.shutter, 0.0F, 1.0F, "%.2f");
  explain_row("The share of the frame the shutter stays open.", why);
  float maxPercent = blur.maxBlur * 100.0F;
  if (inspector_slider_float("Max Blur", &maxPercent, 0.0F, 10.0F, "%.1f%%")) {
    blur.maxBlur = maxPercent / 100.0F;
    changed = true;
  }
  explain_row("The longest smear, as a share of the picture's width.", why);
  ImGui::EndDisabled();
  return changed;
}

/// Draws `fields` of `part` on a card, apart from the card after it; true
/// when one changed.
template <typename Part>
bool draw_group(bool (*fields)(Part &), Part &part) noexcept {
  begin_card();
  const bool changed = fields(part);
  end_card();
  ImGui::Dummy(ImVec2(0.0F, editor_px(4.0F)));
  return changed;
}

/// The window's contents under its bar while its asset is loaded; true when
/// a field changed this frame.
bool draw_document(PostProfileEditorState &state) noexcept {
  rt::PostProfile &profile = state.buffer;
  begin_asset_editor_body(state);
  bool changed = draw_group(&draw_tonemap, profile);
  changed |= draw_group(&draw_grading, profile);
  changed |= draw_group(&draw_depth_of_field, profile.depthOfField);
  changed |= draw_group(&draw_motion_blur, profile.motionBlur);
  quiet_note("Cameras use the saved profile, from the next Play.");
  end_asset_editor_body();
  // Whatever a field let through, the buffer stays a profile the runtime
  // accepts.
  clamp_post_profile(&profile);
  return changed;
}

} // namespace

void draw_post_profile_editor_panel() noexcept {
  PostProfileEditorState &state = editor_session().postProfileEditor;
  if (!state.open) {
    return;
  }
  bool stayOpen = true;
  const bool drawFields =
      begin_asset_editor(kWindow, value_document_ref(state), &stayOpen);
  // Taken before any field can change the buffer, so a gesture records
  // where it truly began.
  const rt::PostProfile beforeFrame = state.buffer;
  bool changed = false;
  bool anyItemActive = false;
  if (drawFields) {
    changed = draw_document(state);
    anyItemActive = ImGui::IsAnyItemActive();
  }
  end_asset_editor();
  if (drawFields) {
    value_document_apply_frame(state, beforeFrame, changed, anyItemActive);
  }
  draw_asset_document_prompt(value_document_ref(state),
                             "Unsaved Post Profile Changes###"
                             "post_profile_unsaved_prompt");
  if (!stayOpen) {
    request_close_value_document(state);
  }
}

} // namespace engine::editor
