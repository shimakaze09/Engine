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
#include "editor_facet_properties.h"
#include "editor_inspector_widgets.h"
#include "editor_material_edit.h"
#include "editor_panels_asset_document.h"
#include "editor_reference_pickers.h"
#include "editor_session.h"
#include "editor_theme.h"
#include "engine/content/asset_metadata.h"
#include "engine/renderer/material.h"
#include "engine/renderer/material_parameter_values.h"
#include "engine/renderer/program_parameters.h"

namespace engine::editor {

namespace {

constexpr const char *kAlphaModeNames[] = {"Opaque", "Mask", "Blend"};
// Index order is the ShadingModel enumerator order, which the combo below
// depends on; a new model needs a name here or it cannot be picked.
constexpr const char *kShadingModelNames[] = {"Physically Based", "Toon",
                                              "Unlit"};
static_assert(std::size(kShadingModelNames) == renderer::kShadingModelCount,
              "name every shading model the renderer defines");
/// What a material with no authored program shades with.
constexpr const char *kShadingModelProgram = "Shading Model";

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
  // An authored surface shades the material in its model's place once
  // the surface's program loads; the empty value is the model itself.
  changed |= draw_asset_reference_picker(
      "Program", content::AssetTypeTag::Surface, &params.program, nullptr,
      kShadingModelProgram);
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

/// One texture slot's row: its label, the slot it shows, and its bit in
/// MaterialTextureSlots::secondUvSet.
struct TextureSlotRow final {
  const char *label;
  content::AssetId renderer::MaterialTextureSlots::*slot;
  std::uint8_t uvBit;
};

// Short, as the Parameters rows are: every list of them sits under a
// Textures heading.
constexpr TextureSlotRow kTextureSlotRows[] = {
    {"Albedo", &renderer::MaterialTextureSlots::albedo,
     renderer::texture_uv::kAlbedoTexture},
    {"Metal/Rough", &renderer::MaterialTextureSlots::metallicRoughness,
     renderer::texture_uv::kMetallicRoughnessTexture},
    {"Emissive", &renderer::MaterialTextureSlots::emissive,
     renderer::texture_uv::kEmissiveTexture},
    {"Occlusion", &renderer::MaterialTextureSlots::occlusion,
     renderer::texture_uv::kOcclusionTexture},
    {"Opacity", &renderer::MaterialTextureSlots::opacity,
     renderer::texture_uv::kOpacityTexture},
};

// The mesh's UV sets a texture slot can sample, in set order.
constexpr const char *kUvSetNames[] = {"First", "Second"};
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
    // Which UV set a set slot samples, under it, as Unreal's texture
    // samplers pick a coordinate index.
    if ((slots.*row.slot) == content::kInvalidAssetId) {
      continue;
    }
    ImGui::PushID(row.label);
    int uvSet = ((slots.secondUvSet & row.uvBit) != 0U) ? 1 : 0;
    if (inspector_combo("UV Set", &uvSet, kUvSetNames,
                        static_cast<int>(std::size(kUvSetNames)))) {
      slots.secondUvSet = static_cast<std::uint8_t>(
          (uvSet == 1) ? (slots.secondUvSet | row.uvBit)
                       : (slots.secondUvSet & ~row.uvBit));
      changed = true;
    }
    ImGui::PopID();
  }
  return changed;
}

/// What a shader parameter row shows: the material's own value, else its
/// parent chain's, else the program's default. A value of another kind
/// than declared, Cleared among them, binds nothing, so the default
/// shows.
renderer::AuthoredParameter shown_parameter(
    const MaterialEditorState &state,
    const renderer::ProgramParameterDeclaration &declared) noexcept {
  const char *name = declared.name.data();
  for (const renderer::MaterialParameterValues *values :
       {&state.parameters, &state.inheritedParameters}) {
    if (const renderer::AuthoredParameter *found =
            renderer::find_authored_parameter(*values, name);
        found != nullptr) {
      // Cleared drops the parent's value, so the default applies.
      if (found->kind != renderer::authored_parameter_kind(declared.type)) {
        break;
      }
      return *found;
    }
  }
  return renderer::default_authored_parameter(declared);
}

/// `value`'s field on its row, by its kind; true when it changed.
bool draw_parameter_value(renderer::AuthoredParameter &value) noexcept {
  const char *label = value.name.data();
  if (value.kind == renderer::AuthoredParameterKind::Texture) {
    return draw_asset_reference_picker(label, content::AssetTypeTag::Texture,
                                       &value.texture);
  }
  const auto components =
      static_cast<int>(renderer::authored_parameter_components(value.kind));
  if (components == 1) {
    return inspector_drag_float(label, &value.value.x, 0.01F, 0.0F, 0.0F);
  }
  const DragRange range{0.01F, 0.0F, 0.0F};
  return inspector_drag_floats(label, &value.value.x, components,
                               ComponentLetters::Xyzw, range);
}

/// Marks the row from `top` to the last item as the material's own value,
/// with a bar at the card's edge, as a variant's override is marked.
void mark_overridden_row(ImVec2 top) noexcept {
  const float x = ImGui::GetWindowPos().x + editor_px(2.0F);
  ImGui::GetWindowDrawList()->AddRectFilled(
      ImVec2(x, top.y), ImVec2(x + editor_px(2.0F), ImGui::GetItemRectMax().y),
      theme_color_u32(current_accent_colors().base));
}

/// One declared parameter's row. Editing an inherited value makes it the
/// material's own; right-clicking an own value offers dropping it. True
/// when the material's values changed.
bool draw_declared_parameter(
    MaterialEditorState &state,
    const renderer::ProgramParameterDeclaration &declared) noexcept {
  const char *name = declared.name.data();
  const bool own =
      renderer::find_authored_parameter(state.parameters, name) != nullptr;
  renderer::AuthoredParameter value = shown_parameter(state, declared);
  ImGui::PushID(name);
  const ImVec2 top = ImGui::GetCursorScreenPos();
  bool changed = draw_parameter_value(value) &&
                 renderer::put_authored_parameter(state.parameters, value);
  if (own) {
    mark_overridden_row(top);
    if (ImGui::BeginPopupContextItem("parameter_menu")) {
      if (ImGui::MenuItem(state.hasParent ? "Revert to Parent"
                                          : "Revert to Default")) {
        changed |= renderer::remove_authored_parameter(state.parameters, name);
      }
      ImGui::EndPopup();
    }
  }
  ImGui::PopID();
  return changed;
}

/// The material's own values its program does not declare: listed, since
/// nothing binds them, each with a way to drop it. True when one was
/// dropped.
bool draw_undeclared_parameters(
    MaterialEditorState &state,
    const renderer::ProgramParameterLayout &layout) noexcept {
  bool changed = false;
  for (std::size_t i = 0U; i < state.parameters.count; ++i) {
    const char *name = state.parameters.entries[i].name.data();
    if (state.parameters.entries[i].kind ==
            renderer::AuthoredParameterKind::Cleared ||
        renderer::find_program_parameter(layout, name) != nullptr) {
      continue;
    }
    ImGui::PushID(name);
    ImGui::TextColored(theme_tone_color(ThemeTone::Warning),
                       "%s: not declared by this shader", name);
    ImGui::SameLine();
    if (ImGui::SmallButton("Remove")) {
      changed = renderer::remove_authored_parameter(state.parameters, name);
    }
    ImGui::PopID();
    if (changed) {
      break; // the entries after `i` moved down
    }
  }
  return changed;
}

/// The Shader Parameters section: a row per parameter the material's
/// program declares, then its own values the program does not declare.
/// Absent when there are neither. True when the material's values changed.
bool draw_shader_parameters(MaterialEditorState &state) noexcept {
  const renderer::ProgramParameterLayout *layout =
      material_editor_declared_parameters();
  if ((layout == nullptr) ||
      ((layout->count == 0U) && (state.parameters.count == 0U))) {
    return false;
  }
  bool changed = false;
  if (section_header("Shader Parameters", Symbol::Material)) {
    begin_card();
    for (std::size_t i = 0U; i < layout->count; ++i) {
      changed |= draw_declared_parameter(state, layout->parameters[i]);
    }
    changed |= draw_undeclared_parameters(state, *layout);
    end_card();
  }
  return changed;
}

/// The Parameters, Shader Parameters and Textures sections, each in its
/// card; true when a field changed.
bool draw_material_sections(MaterialEditorState &state) noexcept {
  bool changed = false;
  if (section_header("Parameters", Symbol::Material)) {
    begin_card();
    changed |= draw_scalar_fields(state.buffer);
    end_card();
  }
  changed |= draw_shader_parameters(state);
  if (section_header("Textures", Symbol::Texture)) {
    begin_card();
    changed |= draw_texture_slot_fields(state.textureSlots);
    end_card();
  }
  return changed;
}

/// The material's path, its parent's, whether it is unsaved, and what an
/// edit does.
void draw_material_heading(const MaterialEditorState &state) noexcept {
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
}

} // namespace

void draw_material_shader(const renderer::Material &params) noexcept {
  int shadingModel = static_cast<int>(params.shadingModel);
  // A copy behind a disabled scope, as the texture pickers below are.
  std::uint64_t program = params.program;
  ImGui::BeginDisabled();
  static_cast<void>(
      inspector_combo("Shader", &shadingModel, kShadingModelNames,
                      static_cast<int>(renderer::kShadingModelCount)));
  if (program != content::kInvalidAssetId) {
    static_cast<void>(draw_asset_reference_picker(
        "Program", content::AssetTypeTag::Surface, &program));
  }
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
  const renderer::MaterialParameterValues beforeFrameParameters =
      state.parameters;
  const bool drawFields = visible && state.found;
  if (drawFields) {
    draw_material_heading(state);
    changed |= draw_material_sections(state);

    ImGui::Separator();
    draw_asset_document_save_row(material_editor_document());

    anyItemActive = ImGui::IsAnyItemActive();
  }
  ImGui::End();

  if (drawFields) {
    material_editor_apply_frame(beforeFrameParams, beforeFrameSlots, changed,
                                anyItemActive, &beforeFrameParameters);
  }

  draw_asset_document_prompt(material_editor_document(),
                             "Unsaved Material Changes###material_unsaved_"
                             "prompt");

  if (!stillOpen) {
    request_close_material_editor();
  }
}

} // namespace engine::editor
