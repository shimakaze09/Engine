// Implements the Post Profile Editor panel declared in
// editor_panels_post_profile.h: the profile's display transform, its
// exposure (with the stops it amounts to), its grading LUT and the grade's
// strength, its depth of field, and the save row and unsaved-change
// prompt every asset editor shares. Every frame's edits go through clamp_post_profile, so the buffer
// is always a profile the runtime accepts; the decisions are the value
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

// In renderer::TonemapOperator's value order.
constexpr const char *kTonemapNames[] = {"Reinhard", "ACES", "Uncharted 2",
                                         "Neutral"};
static_assert(std::size(kTonemapNames) == renderer::kTonemapOperatorCount,
              "every tonemap operator needs a label");

/// The lens's fields: on or off, then its focus distance, aperture and
/// focal length; true when one changed this frame.
bool draw_depth_of_field(renderer::DepthOfField &dof) noexcept {
  ImGui::Separator();
  begin_property("Depth of Field");
  bool changed = toggle_switch(kPropertyValueId, &dof.enabled);
  end_property();
  ImGui::BeginDisabled(!dof.enabled);
  changed |= inspector_drag_float("Focus Distance", &dof.focusDistance, 0.05F,
                                  0.1F, 10000.0F, "%.2f m");
  changed |= inspector_drag_float("Aperture", &dof.fStop, 0.05F, 0.7F, 64.0F,
                                  "f/%.1f");
  changed |= inspector_drag_float("Focal Length", &dof.focalLength, 0.5F,
                                  1.0F, 1000.0F, "%.0f mm");
  ImGui::EndDisabled();
  return changed;
}

/// The shutter's fields: on or off, then its shutter share and longest
/// smear; true when one changed this frame.
bool draw_motion_blur(renderer::MotionBlur &blur) noexcept {
  ImGui::Separator();
  begin_property("Motion Blur");
  bool changed = toggle_switch(kPropertyValueId, &blur.enabled);
  end_property();
  ImGui::BeginDisabled(!blur.enabled);
  changed |= inspector_slider_float("Shutter", &blur.shutter, 0.0F, 1.0F,
                                    "%.2f of a frame");
  float maxPercent = blur.maxBlur * 100.0F;
  if (inspector_slider_float("Max Blur", &maxPercent, 0.0F, 10.0F,
                             "%.1f%% of width")) {
    blur.maxBlur = maxPercent / 100.0F;
    changed = true;
  }
  ImGui::EndDisabled();
  return changed;
}

/// The profile's fields; true when one changed this frame.
bool draw_fields(rt::PostProfile &profile) noexcept {
  int tonemap = static_cast<int>(profile.tonemap);
  bool changed = inspector_combo("Tonemap", &tonemap, kTonemapNames,
                                 static_cast<int>(std::size(kTonemapNames)));
  profile.tonemap = static_cast<renderer::TonemapOperator>(tonemap);
  changed |= inspector_drag_float("Exposure", &profile.exposure, 0.01F,
                                  rt::kMinPostExposure, rt::kMaxPostExposure,
                                  "%.3f");
  ImGui::TextDisabled("%+.2f stops", std::log2(profile.exposure));
  ImGui::Separator();
  std::uint64_t lutId = runtime::editor_asset_id(profile.gradingLut);
  changed |= draw_asset_reference_picker(
      "Grading LUT", content::AssetTypeTag::Texture, &lutId,
      &profile.gradingLut);
  const bool grades = core::asset_ref_is_valid(profile.gradingLut);
  ImGui::BeginDisabled(!grades);
  changed |= inspector_slider_float("Strength", &profile.gradingStrength, 0.0F,
                                    1.0F, "%.2f");
  ImGui::EndDisabled();
  ImGui::TextDisabled(grades ? "A strip of N cells of N x N texels, as "
                               "Unity and Unreal export it."
                             : "No LUT: the image is not graded.");
  changed |= draw_depth_of_field(profile.depthOfField);
  return draw_motion_blur(profile.motionBlur) || changed;
}

/// The panel's contents while its asset is loaded; true when a field
/// changed this frame.
bool draw_document(PostProfileEditorState &state) noexcept {
  ImGui::TextDisabled("%s", state.virtualPath);
  if (value_document_is_dirty(state)) {
    ImGui::SameLine();
    ImGui::TextColored(theme_tone_color(ThemeTone::Warning), "(unsaved)");
  }
  ImGui::Separator();
  const bool changed = draw_fields(state.buffer);
  // Whatever a field let through, the buffer stays a profile the runtime
  // accepts.
  clamp_post_profile(&state.buffer);
  ImGui::Separator();
  ImGui::TextDisabled("A camera uses the saved profile from the next Play.");
  draw_asset_document_save_row(value_document_ref(state));
  return changed;
}

} // namespace

void draw_post_profile_editor_panel() noexcept {
  PostProfileEditorState &state = editor_session().postProfileEditor;
  if (!state.open) {
    return;
  }
  bool stillOpen = true;
  ImGui::SetNextWindowSize(ImVec2(editor_px(380.0F), editor_px(320.0F)),
                           ImGuiCond_FirstUseEver);
  const bool visible = ImGui::Begin("Post Profile Editor", &stillOpen);
  track_asset_document_undo_target(state);
  // Taken before any widget can change the buffer, so a gesture records
  // where it truly began.
  const rt::PostProfile beforeFrame = state.buffer;
  bool changed = false;
  bool anyItemActive = false;
  const bool drawFields = visible && state.found;
  if (visible && !state.found) {
    ImGui::TextColored(theme_tone_color(ThemeTone::Danger),
                       "Failed to load Post Profile: %s", state.virtualPath);
  }
  if (drawFields) {
    changed = draw_document(state);
    anyItemActive = ImGui::IsAnyItemActive();
  }
  ImGui::End();
  if (drawFields) {
    value_document_apply_frame(state, beforeFrame, changed, anyItemActive);
  }
  draw_asset_document_prompt(value_document_ref(state),
                             "Unsaved Post Profile Changes###"
                             "post_profile_unsaved_prompt");
  if (!stillOpen) {
    request_close_value_document(state);
  }
}

} // namespace engine::editor
