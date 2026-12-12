// Implements the material editor panel declared in editor_panels_material.h:
// the field widgets, with the undo-target tracking, save row and
// unsaved-change prompt every asset editor shares
// (editor_panels_asset_document.h); and the greyed material summary, drawn
// from the same shading model names and texture slot rows so the two
// always agree.
// The decisions themselves are production logic in editor_material_edit.cpp;
// this file only presents them.

#include "editor_panels_material.h"

#include <iterator>

#if defined(__clang__) && (defined(__x86_64__) || defined(__i386__)) &&        \
    !defined(__PRFCHWINTRIN_H)
#define __PRFCHWINTRIN_H // NOLINT(bugprone-reserved-identifier)
#endif

#include "imgui.h"

#include "editor_facet_controls.h"
#include "editor_inspector_widgets.h"
#include "editor_material_edit.h"
#include "editor_panels_asset_document.h"
#include "editor_reference_pickers.h"
#include "editor_session.h"
#include "editor_theme.h"
#include "engine/content/asset_metadata.h"
#include "engine/renderer/material.h"

namespace engine::editor {

namespace {

constexpr const char *kAlphaModeNames[] = {"Opaque", "Mask", "Blend"};
// Index order is the ShadingModel enumerator order, which the combo below
// depends on; a new model needs a name here or it cannot be picked.
constexpr const char *kShadingModelNames[] = {"Physically Based", "Toon",
                                              "Unlit"};
static_assert(std::size(kShadingModelNames) == renderer::kShadingModelCount,
              "name every shading model the renderer defines");

/// Draws every scalar/vector/enum field; returns true if any changed.
bool draw_scalar_fields(renderer::Material &params) noexcept {
  bool changed = false;
  // First, because it decides which of the fields below the shading
  // actually reads: an unlit surface ignores roughness and metallic.
  int shadingModel = static_cast<int>(params.shadingModel);
  if (inspector_combo("Shading Model", &shadingModel, kShadingModelNames,
                     static_cast<int>(renderer::kShadingModelCount))) {
    params.shadingModel = static_cast<renderer::ShadingModel>(shadingModel);
    changed = true;
  }
  // Both are linear, as the shaders read them; the fields show and pick
  // their sRGB encoding so the swatch matches the surface.
  changed |= inspector_linear_color3("Albedo", &params.albedo.x);
  // HDR, as Unity's emission colour is: a glowing surface is authored
  // above 1 so bloom picks it up.
  changed |= inspector_linear_color3("Emissive", &params.emissive.x,
                                     ImGuiColorEditFlags_HDR |
                                         ImGuiColorEditFlags_Float);
  changed |= inspector_slider_float("Roughness", &params.roughness, 0.0F,
                                    1.0F, "%.2f");
  changed |= inspector_slider_float("Metallic", &params.metallic, 0.0F, 1.0F,
                                    "%.2f");
  changed |=
      inspector_slider_float("Opacity", &params.opacity, 0.0F, 1.0F, "%.2f");

  int alphaMode = static_cast<int>(params.alphaMode);
  if (inspector_combo("Alpha Mode", &alphaMode, kAlphaModeNames, 3)) {
    params.alphaMode = static_cast<renderer::AlphaMode>(alphaMode);
    changed = true;
  }
  if (params.alphaMode == renderer::AlphaMode::Mask) {
    changed |= inspector_slider_float("Alpha Cutoff", &params.alphaCutoff,
                                      0.0F, 1.0F, "%.2f");
  }

  const DragRange uvRange{0.01F, 0.0F, 0.0F};
  changed |= inspector_drag_floats("UV Tiling", &params.uvTiling.x, 2,
                                   ComponentLetters::Uv, uvRange);
  changed |= inspector_drag_floats("UV Offset", &params.uvOffset.x, 2,
                                   ComponentLetters::Uv, uvRange);
  return changed;
}

/// One texture slot's row: its label and the slot it shows.
struct TextureSlotRow final {
  const char *label;
  content::AssetId renderer::MaterialTextureSlots::*slot;
};

// Short, as the Parameters rows are: every list of them sits under a
// Textures heading.
constexpr TextureSlotRow kTextureSlotRows[] = {
    {"Albedo", &renderer::MaterialTextureSlots::albedo},
    {"Metal/Rough", &renderer::MaterialTextureSlots::metallicRoughness},
    {"Emissive", &renderer::MaterialTextureSlots::emissive},
    {"Occlusion", &renderer::MaterialTextureSlots::occlusion},
    {"Opacity", &renderer::MaterialTextureSlots::opacity},
};
#define ENGINE_COUNT_TEXTURE_SLOT(...) +1U
static_assert(std::size(kTextureSlotRows) ==
                  (0U ENGINE_MATERIAL_TEXTURE_FIELDS(ENGINE_COUNT_TEXTURE_SLOT)),
              "label every texture slot a material has");
#undef ENGINE_COUNT_TEXTURE_SLOT

/// Draws every texture-slot picker; returns true if any changed. Pickers
/// share the searchable asset-reference widget, so texture slots use the
/// same picker as every other asset reference, not a raw path field.
bool draw_texture_slot_fields(renderer::MaterialTextureSlots &slots) noexcept {
  bool changed = false;
  for (const TextureSlotRow &row : kTextureSlotRows) {
    changed |= draw_asset_reference_picker(
        row.label, content::AssetTypeTag::Texture, &(slots.*row.slot));
  }
  return changed;
}

/// The Parameters and Textures sections, each in its card; true when a
/// field changed.
bool draw_material_sections(MaterialEditorState &state) noexcept {
  bool changed = false;
  if (section_header("Parameters", Symbol::Material)) {
    begin_card();
    changed |= draw_scalar_fields(state.buffer);
    end_card();
  }
  if (section_header("Textures", Symbol::Texture)) {
    begin_card();
    changed |= draw_texture_slot_fields(state.textureSlots);
    end_card();
  }
  return changed;
}

} // namespace

void draw_material_shader(const renderer::Material &params) noexcept {
  int shadingModel = static_cast<int>(params.shadingModel);
  ImGui::BeginDisabled();
  static_cast<void>(
      inspector_combo("Shader", &shadingModel, kShadingModelNames,
                      static_cast<int>(renderer::kShadingModelCount)));
  ImGui::EndDisabled();
}

void draw_material_textures(const renderer::MaterialTextureSlots &slots) noexcept {
  ImGui::SeparatorText("Textures");
  // A copy behind a disabled scope: the pickers show what the material
  // holds and nothing they do reaches it.
  renderer::MaterialTextureSlots shown = slots;
  ImGui::BeginDisabled();
  for (const TextureSlotRow &row : kTextureSlotRows) {
    static_cast<void>(draw_asset_reference_picker(
        row.label, content::AssetTypeTag::Texture, &(shown.*row.slot)));
  }
  ImGui::EndDisabled();
}

void draw_material_editor_panel() noexcept {
  MaterialEditorState &state = material_editor_state();
  if (!state.open) {
    return;
  }

  bool stillOpen = true;
  ImGui::SetNextWindowSize(ImVec2(editor_px(420.0F), editor_px(520.0F)),
                           ImGuiCond_FirstUseEver);
  const bool visible = ImGui::Begin("Material Editor", &stillOpen);
  track_asset_document_undo_target(state);

  if (visible && !state.found) {
    ImGui::TextColored(theme_tone_color(ThemeTone::Danger),
                       "Failed to load material: %s", state.virtualPath);
  }

  bool changed = false;
  bool anyItemActive = false;
  // The gesture's "before" snapshot: taken before any widget below can
  // mutate the buffer, so material_editor_apply_frame always records the
  // true pre-edit value on the first changed frame of a drag/interaction.
  const renderer::Material beforeFrameParams = state.buffer;
  const renderer::MaterialTextureSlots beforeFrameSlots = state.textureSlots;
  const bool drawFields = visible && state.found;
  if (drawFields) {
    ImGui::TextDisabled("%s", state.virtualPath);
    if (state.hasParent) {
      ImGui::TextDisabled("Parent: %s", state.parentVirtualPath);
    }
    if (material_editor_is_dirty()) {
      ImGui::SameLine();
      ImGui::TextColored(theme_tone_color(ThemeTone::Warning), "(unsaved)");
    }
    ImGui::TextDisabled(
        "Edits apply live to the viewport immediately; Save writes to disk.");
    ImGui::Separator();

    changed |= draw_material_sections(state);

    ImGui::Separator();
    draw_asset_document_save_row(material_editor_document());

    anyItemActive = ImGui::IsAnyItemActive();
  }
  ImGui::End();

  if (drawFields) {
    material_editor_apply_frame(beforeFrameParams, beforeFrameSlots, changed,
                                anyItemActive);
  }

  draw_asset_document_prompt(material_editor_document(),
                             "Unsaved Material Changes###material_unsaved_"
                             "prompt");

  if (!stillOpen) {
    request_close_material_editor();
  }
}

} // namespace engine::editor
