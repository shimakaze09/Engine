// Implements the Inspector's per-component custom drawers and the
// registry-generated Add Component menu declared in
// editor_panels_inspector_custom.h.

#include "editor_panels_inspector_custom.h"

#if defined(__clang__) && (defined(__x86_64__) || defined(__i386__)) &&        \
    !defined(__PRFCHWINTRIN_H)
#define __PRFCHWINTRIN_H // NOLINT(bugprone-reserved-identifier)
#endif

#include "imgui.h"

#include <algorithm>
#include <cfloat>
#include <cstdio>
#include <cstring>

#include "editor_audio_preview.h"
#include "editor_commands.h"
#include "editor_entity_symbol.h"
#include "editor_facet_combos.h"
#include "editor_facet_controls.h"
#include "editor_facet_menus.h"
#include "editor_facet_properties.h"
#include "editor_facet_tooltip.h"
#include "editor_inspector_metadata.h"
#include "editor_inspector_widgets.h"
#include "editor_material_edit.h"
#include "editor_nav_mesh_bake.h"
#include "editor_panels_inspector_generic.h"
#include "editor_panels_material.h"
#include "editor_particle_edit.h"
#include "editor_reference_pickers.h"
#include "editor_session.h"
#include "editor_theme.h"
#include "engine/core/string_util.h"
#include "engine/renderer/asset_database.h"
#include "engine/runtime/camera_component_update.h"
#include "engine/runtime/editor_asset_service.h"
#include "engine/runtime/editor_bridge.h"

namespace engine::editor {

namespace {

void mark_modified(bool *modified, bool changed) noexcept {
  if ((modified != nullptr) && changed) {
    *modified = true;
  }
}

/// Predicate restricting the mesh's scene-capture-source entity picker to
/// entities that actually carry a SceneCaptureComponent.
bool entity_has_scene_capture(const runtime::World &world,
                              runtime::Entity entity, const void *) noexcept {
  runtime::SceneCaptureComponent capture{};
  return world.get_scene_capture_component(entity, &capture);
}

} // namespace

bool draw_sky_light_component_fields(runtime::SkyLightComponent &skyLight,
                                     bool editable) noexcept {
  if (!editable) {
    ImGui::BeginDisabled();
  }
  const bool modified = draw_asset_reference_picker(
      "Environment", content::AssetTypeTag::Environment,
      &skyLight.environmentAssetId, &skyLight.environmentRef);
  explain_row("The surroundings, as an .hdr picture, that light the scene and "
              "show in its reflections.");
  if (!editable) {
    ImGui::EndDisabled();
  }
  return modified;
}

namespace {

/// Under the source's Sound, the button that plays it in the editor or
/// stops it. For editing only: in play the source itself sounds.
void draw_audio_preview_button(
    runtime::Entity entity,
    const runtime::AudioSourceComponent &source) noexcept {
  if (audio_preview_entity() == entity) {
    if (value_button("Stop")) {
      stop_audio_preview();
    }
    return;
  }
  const bool playing = !world_is_editable();
  const bool silent = !core::asset_ref_is_valid(source.soundRef);
  ImGui::BeginDisabled(playing || silent);
  if (value_button("Preview")) {
    static_cast<void>(start_audio_preview(entity, source));
  }
  ImGui::EndDisabled();
  const char *const help =
      playing ? "Stop to hear it by itself"
              : (silent ? "Choose a Sound to hear it"
                        : "Plays the sound at the volume and pitch set below");
  show_item_tooltip("%s", help);
}

} // namespace

bool draw_audio_source_fields(runtime::Entity entity,
                              runtime::AudioSourceComponent &source,
                              bool showAdvanced) noexcept {
  // The component carries only the reference; the picker works in this
  // session's asset ids, so the id is looked up from it each draw.
  std::uint64_t soundId = runtime::editor_asset_id(source.soundRef);
  const bool modified = draw_asset_reference_picker(
      "Sound", content::AssetTypeTag::Audio, &soundId, &source.soundRef);
  explain_row("The sound file it plays.");
  draw_audio_preview_button(entity, source);
  return draw_reflected_component_fields(kAudioSourceTypeName, &source,
                                         showAdvanced) ||
         modified;
}

bool draw_material_slots_fields(runtime::MaterialSlotsComponent &slots,
                                bool editable) noexcept {
  if (!editable) {
    ImGui::BeginDisabled();
  }
  bool modified = false;
  for (std::size_t i = 0U; i < runtime::MaterialSlotsComponent::kSlots; ++i) {
    char label[24] = {};
    std::snprintf(label, sizeof(label), "Slot %zu", i + 1U);
    modified =
        draw_asset_reference_picker(
            label, content::AssetTypeTag::Material, &slots.materialAssetIds[i],
            &slots.materialRefs[i], "Mesh's Material") ||
        modified;
    explain_row("The material of the mesh's parts that use this slot; without "
                "one they have the Mesh's own.");
  }
  if (!editable) {
    ImGui::EndDisabled();
  }
  return modified;
}

bool draw_particle_emitter_fields(runtime::ParticleEmitterComponent &emitter,
                                  bool showAdvanced) noexcept {
  std::uint64_t systemId = runtime::editor_asset_id(emitter.systemRef);
  const bool modified = draw_asset_reference_picker(
      "Particle System", content::AssetTypeTag::ParticleSystem, &systemId,
      &emitter.systemRef);
  explain_row("The effect it plays. Any number of emitters can play one.");
  char systemPath[260] = {};
  if ((systemId != 0ULL) && value_button("Edit Particle System...") &&
      runtime::editor_asset_display_path(systemId, systemPath,
                                         sizeof(systemPath))) {
    open_particle_editor(editor_session().particleEditor, systemPath);
  }
  return draw_reflected_component_fields(kParticleEmitterTypeName, &emitter,
                                         showAdvanced) ||
         modified;
}

namespace {

/// Says whether the camera is the one the game shows, and which is when
/// it is not: computed from the authored components, so it reads correctly
/// in Edit mode too, not only while the camera manager is populated during
/// Play.
void draw_camera_selection(runtime::Entity entity,
                           const runtime::CameraComponent &camera) noexcept {
  if (editor_session().world == nullptr) {
    return;
  }
  const runtime::World &world = *editor_session().world;
  std::uint32_t tieCount = 0U;
  const runtime::Entity shown =
      runtime::find_authored_active_camera(world, &tieCount);
  if (!camera.active) {
    ImGui::TextDisabled("Not active: the game does not show this camera.");
  } else if (shown != entity) {
    char label[kEntityLabelSize] = {};
    entity_display_label(world, shown, label, sizeof(label));
    ImGui::TextDisabled("The game shows %s, which comes first by Priority.",
                        label);
  } else if (tieCount > 0U) {
    ImGui::TextColored(theme_tone_color(ThemeTone::Warning),
                       "The game shows this camera, but %u other%s the same "
                       "Priority.",
                       tieCount, (tieCount == 1U) ? " has" : "s have");
  } else {
    ImGui::TextColored(theme_tone_color(ThemeTone::Success),
                       "The game shows this camera.");
  }
}

} // namespace

bool draw_camera_fields(runtime::Entity entity, runtime::CameraComponent &camera,
                        bool showAdvanced) noexcept {
  std::uint64_t profileId = runtime::editor_asset_id(camera.postProfileRef);
  bool modified = draw_asset_reference_picker(
      "Post Profile", content::AssetTypeTag::PostProfile, &profileId,
      &camera.postProfileRef);
  explain_row("How this camera's picture is finished: its tone, exposure, "
              "color grade and lens. None leaves it to the project's "
              "settings.");
  char profilePath[260] = {};
  if ((profileId != 0ULL) && value_button("Edit Post Profile...") &&
      runtime::editor_asset_display_path(profileId, profilePath,
                                         sizeof(profilePath))) {
    open_value_document(editor_session().postProfileEditor, profilePath);
  }
  // Projection is a reflected uint32 whose Enum metadata drives a named
  // combo inside the generic loop (shared with multi-edit), so no
  // hand-drawn selector precedes it.
  modified = draw_reflected_component_fields("engine::runtime::CameraComponent",
                                             &camera, showAdvanced) ||
             modified;
  draw_layer_mask_field("Culling Mask", camera.cullingMask, &modified,
                        LayerNameSet::Render);
  explain_row("The render layers this camera draws; it sees nothing of the "
              "others, not even their shadows.");
  draw_layer_mask_field("Overlay Layers", camera.overlayMask, &modified,
                        LayerNameSet::Render);
  explain_row("Render layers drawn over the finished picture in their exact "
              "colors, with no light or shadow, as an interface needs.");
  draw_camera_selection(entity, camera);
  return modified;
}

namespace {

/// Blockout material presets: named albedo, roughness, metallic and
/// opacity sets, one chosen applied to `mesh` as one undoable edit through
/// the history. Returns whether one was applied.
bool draw_material_presets(runtime::Entity entity,
                           const runtime::MeshComponent &mesh) noexcept {
  static const struct {
    const char *name;
    math::Vec3 albedo;
    float roughness;
    float metallic;
    float opacity;
  } kMaterialPresets[] = {
      {"Grass", math::Vec3(0.22F, 0.55F, 0.21F), 0.90F, 0.0F, 1.0F},
      {"Stone", math::Vec3(0.45F, 0.45F, 0.47F), 0.85F, 0.0F, 1.0F},
      {"Sand", math::Vec3(0.83F, 0.75F, 0.55F), 0.95F, 0.0F, 1.0F},
      {"Wood", math::Vec3(0.48F, 0.33F, 0.19F), 0.80F, 0.0F, 1.0F},
      {"Snow", math::Vec3(0.92F, 0.94F, 0.97F), 0.70F, 0.0F, 1.0F},
      {"Metal", math::Vec3(0.75F, 0.77F, 0.80F), 0.30F, 1.0F, 1.0F},
      {"Water", math::Vec3(0.12F, 0.35F, 0.55F), 0.15F, 0.0F, 0.75F},
  };
  bool applied = false;
  begin_property("Preset");
  cap_value_width(kChoiceWidth);
  if (begin_combo(kPropertyValueId, "Choose...")) {
    for (const auto &preset : kMaterialPresets) {
      if (choice_item(preset.name, false)) {
        ComponentEditSnapshot after{};
        after.mesh = mesh;
        after.mesh.albedo = preset.albedo;
        after.mesh.roughness = preset.roughness;
        after.mesh.metallic = preset.metallic;
        after.mesh.opacity = preset.opacity;
        execute_component_add(entity, ComponentEditType::Mesh, after);
        applied = true;
      }
    }
    ImGui::EndCombo();
  }
  end_property();
  explain_row("Sets the color, roughness, metallic and opacity below to those "
              "of a common surface.");
  return applied;
}

/// What a mesh with no material reference draws with, as Unity's new
/// objects draw with its Default-Material: the engine's default material
/// parameters -- Physically Based shading, no textures -- with the mesh's
/// own albedo, roughness, metallic and opacity in place of the material's.
constexpr const char *kDefaultMaterialName = "Default Material";

/// The material the mesh draws with, under its Material row, as Unity's
/// Inspector shows a renderer's material: its shader and textures,
/// greyed, and for the Default Material between them the mesh's own
/// values, which it draws with. A referenced material's values are its
/// own, edited in the Material Editor its button opens, and the mesh's
/// are only its fallback, so they are not offered. Returns whether a
/// value changed.
bool draw_mesh_material(runtime::MeshComponent &mesh) noexcept {
  if (mesh.materialAssetId != 0ULL) {
    const runtime::EditorMaterialState material =
        runtime::editor_loaded_material(mesh.materialAssetId);
    if (!material.found) {
      return false;
    }
    char materialPath[260] = {};
    if (value_button("Edit Material...") &&
        runtime::editor_asset_display_path(mesh.materialAssetId, materialPath,
                                           sizeof(materialPath))) {
      open_material_editor(materialPath);
    }
    draw_material_shader(material.params);
    draw_material_textures(material.textureSlots);
    return false;
  }
  draw_material_shader(renderer::Material{});
  bool modified = inspector_linear_color3("Albedo", &mesh.albedo.x);
  explain_row("The surface's own color.");
  mark_modified(&modified, draw_finish_rows(&mesh.roughness, &mesh.metallic,
                                            &mesh.opacity));
  draw_material_textures(renderer::MaterialTextureSlots{});
  return modified;
}

/// The render layers the mesh is on and whether it casts and receives
/// shadows. Returns whether any changed.
bool draw_mesh_visibility(runtime::MeshComponent &mesh) noexcept {
  bool modified = false;
  draw_layer_mask_field("Render Layers", mesh.layers, &modified,
                        LayerNameSet::Render);
  explain_row("The layers the mesh is on. A camera or a light leaves out the "
              "ones its Culling Mask does.");
  mark_modified(&modified, switch_row("Cast Shadows", &mesh.castShadows));
  explain_row("Whether it throws shadows on what is behind it.");
  mark_modified(&modified, switch_row("Receive Shadows", &mesh.receiveShadows));
  explain_row("Whether other things' shadows fall on it.");
  return modified;
}

} // namespace

bool draw_mesh_component_fields(runtime::Entity entity,
                                runtime::MeshComponent &mesh,
                                bool editable) noexcept {
  bool modifiedValue = false;
  bool *modified = &modifiedValue;
  if (!editable) {
    ImGui::BeginDisabled();
  }

  mark_modified(modified,
               draw_asset_reference_picker("Mesh", content::AssetTypeTag::Mesh,
                                          &mesh.meshAssetId, &mesh.meshRef));
  explain_row("The shape that is drawn.");
  mark_modified(modified,
                draw_asset_reference_picker(
                    "Material", content::AssetTypeTag::Material,
                    &mesh.materialAssetId, &mesh.materialRef,
                    kDefaultMaterialName));
  explain_row("What the surface looks like. The Default Material takes the "
              "color and finish set below.");
  // A preset sets the mesh's own values, which only the Default Material
  // draws with.
  const bool preset = editable && (mesh.materialAssetId == 0ULL) &&
                      draw_material_presets(entity, mesh);
  mark_modified(modified, draw_mesh_material(mesh));
  mark_modified(modified, draw_entity_reference_picker(
                              "Capture Source", &mesh.sceneCaptureSourceId,
                              EntityPickerFilter{&entity_has_scene_capture}));
  explain_row("Shows what a Scene Capture sees on the surface, in place of its "
              "Albedo texture, as a screen or a mirror does.");
  group_heading("Rendering");
  mark_modified(modified, draw_mesh_visibility(mesh));

  if (!editable) {
    ImGui::EndDisabled();
  }
  // A preset went through the history, and `mesh` still holds the values
  // from before it: the caller applies nothing this frame.
  return modifiedValue && !preset;
}

bool draw_light_type_combo(runtime::LightComponent &light) noexcept {
  // Metadata-driven enum labels (editor_inspector_metadata's Enum widget
  // kind); a fallback pair keeps this combo working even if the metadata
  // row were ever removed, since Kind has no Enum case to enforce it at
  // compile time the way reflected fields are.
  constexpr const char *kFallbackNames[] = {"Directional", "Point"};
  const FieldMetadata *meta = find_field_metadata(
      "engine::runtime::LightComponent", "type");
  const char *const *names =
      (meta != nullptr) ? meta->enumLabels : kFallbackNames;
  const int count = (meta != nullptr)
                        ? static_cast<int>(meta->enumLabelCount)
                        : 2;

  int currentType = static_cast<int>(light.type);
  const bool changed = inspector_combo("Type", &currentType, names, count);
  explain_row((meta != nullptr) ? meta->tooltip : nullptr);
  if (changed) {
    light.type = static_cast<runtime::LightType>(currentType);
  }
  return changed;
}

bool draw_animation_component_fields(
    runtime::AnimationComponent &animation) noexcept {
  bool modified =
      draw_path_reference_picker("Controller", animation.controllerPath,
                                 sizeof(animation.controllerPath), ".animctrl");
  explain_row("The states it moves between and the clip each one plays.");
  mark_modified(&modified, switch_row("Playing", &animation.playing));
  explain_row("Whether it moves; off holds the pose it is in.");
  mark_modified(&modified,
                inspector_drag_float("Playback Speed",
                                     &animation.playbackSpeed, 0.01F, 0.0F,
                                     8.0F));
  explain_row("How fast it plays: 1 is as made, 2 twice as fast.");
  return modified;
}

namespace {

/// The box a surface bakes and the agent it bakes for.
bool draw_nav_mesh_settings(
    runtime::NavMeshSurfaceComponent &surface) noexcept {
  bool modified = inspector_drag_float3("Half Extents", &surface.halfExtents.x,
                                        0.1F, 0.1F, 1000.0F);
  explain_row("Half the size of the box it bakes around the object, in meters. "
              "The box does not turn or grow with the object.");
  mark_modified(&modified, inspector_drag_float("Cell Size", &surface.cellSize,
                                                0.01F, 0.05F, 4.0F));
  explain_row("How fine the map is, in meters: smaller cells follow edges more "
              "closely and take longer to bake.");
  mark_modified(&modified,
                inspector_drag_float("Agent Radius", &surface.agentRadius,
                                     0.01F, 0.0F, 10.0F));
  explain_row("The radius of the widest agent, in meters; the map keeps this "
              "far from walls.");
  mark_modified(&modified,
                inspector_drag_float("Agent Height", &surface.agentHeight,
                                     0.01F, 0.1F, 20.0F));
  explain_row("The height of the tallest agent, in meters; nowhere lower can "
              "be walked.");
  mark_modified(&modified, inspector_drag_float("Max Climb", &surface.maxClimb,
                                                0.01F, 0.0F, 10.0F));
  explain_row("The highest step an agent walks up, in meters.");
  mark_modified(&modified,
                inspector_drag_float("Max Slope", &surface.maxSlopeDegrees,
                                     0.5F, 0.0F, 89.0F, "%.1f"));
  explain_row("The steepest ground an agent walks on, in degrees.");
  return modified;
}

} // namespace

bool draw_nav_mesh_surface_fields(runtime::Entity entity,
                                  runtime::NavMeshSurfaceComponent &surface,
                                  bool bakeable) noexcept {
  bool modified = draw_nav_mesh_settings(surface);
  mark_modified(&modified, draw_path_reference_picker(
                               "Nav Mesh File", surface.navMeshPath,
                               sizeof(surface.navMeshPath), ".navmesh"));
  explain_row("The baked map the scene's agents walk by. Bake writes it, under "
              "a name of its own when there is none.");

  // One report, for the surface baked last: a bake is one click, and its
  // outcome belongs beside the button that made it.
  static runtime::Entity reportedEntity{};
  static NavMeshBakeReport report{};
  if (!bakeable) {
    ImGui::BeginDisabled();
  }
  if (value_button("Bake") && (editor_session().world != nullptr)) {
    report = bake_nav_mesh_surface_file(*editor_session().world, entity,
                                        surface.navMeshPath,
                                        sizeof(surface.navMeshPath));
    reportedEntity = entity;
    // A bake that chose the file's name changed the surface: the edit
    // records it, so Undo and Save see the path.
    mark_modified(&modified, report.written);
  }
  if (!bakeable) {
    ImGui::EndDisabled();
  }
  show_item_tooltip(bakeable ? "Finds where agents can walk inside the box and "
                               "saves it to the Nav Mesh File"
                             : "Stop Play to bake");
  if ((reportedEntity == entity) && (report.message[0] != '\0')) {
    quiet_note(report.message,
               report.written ? ThemeTone::Secondary : ThemeTone::Danger);
  }
  return modified;
}

namespace {

/// The meshes a patch's copies are drawn with, one row each.
bool draw_foliage_meshes(runtime::FoliagePatchComponent &foliage) noexcept {
  bool changed = false;
  for (std::size_t lod = 0U; lod < runtime::FoliagePatchComponent::kMaxLods;
       ++lod) {
    char label[32] = {};
    std::snprintf(label, sizeof(label), "LOD %zu Mesh", lod);
    changed |= draw_asset_reference_picker(label, content::AssetTypeTag::Mesh,
                                           &foliage.meshAssetIds[lod],
                                           &foliage.meshRefs[lod]);
    explain_row("A mesh the plants can be drawn with. Each plant picks one by "
                "its LOD Index; where that one is None, it takes the first "
                "that is set.");
  }
  return changed;
}

/// How a patch's copies look and sway.
bool draw_foliage_look(runtime::FoliagePatchComponent &foliage) noexcept {
  bool changed = inspector_linear_color3("Albedo", &foliage.albedo.x);
  explain_row("The plants' own color.");
  changed |=
      draw_finish_rows(&foliage.roughness, &foliage.metallic, &foliage.opacity);
  changed |= inspector_drag_float("Wind Strength", &foliage.windStrength, 0.01F,
                                  0.0F, 5.0F, "%.2f");
  explain_row("How far the plants sway, in meters; 0 holds them still.");
  changed |= inspector_drag_float("Wind Frequency", &foliage.windFrequency,
                                  0.05F, 0.0F, 20.0F, "%.2f");
  explain_row("How close together the waves of wind cross the ground; at 0 "
              "the whole patch leans as one.");
  return changed;
}

/// One plant's rows.
bool draw_foliage_instance(runtime::FoliageInstance &instance) noexcept {
  bool changed =
      inspector_drag_float3("Offset", &instance.offset.x, 0.05F, 0.0F, 0.0F);
  explain_row("Where the plant stands from the object, in meters.");
  changed |= inspector_drag_float("Scale", &instance.scale, 0.01F, 0.05F, 10.0F,
                                  "%.2f");
  explain_row("How big the plant is; 1 is its mesh's own size.");
  changed |= inspector_drag_float("Phase", &instance.phase, 0.05F, -100.0F,
                                  100.0F, "%.2f");
  explain_row("Where in its sway the plant starts, so that a patch does not "
              "move as one.");
  auto lodIndex = static_cast<std::int32_t>(instance.lodIndex);
  if (inspector_slider_int(
          "LOD Index", &lodIndex, 0,
          static_cast<std::int32_t>(runtime::FoliagePatchComponent::kMaxLods -
                                    1U))) {
    instance.lodIndex = static_cast<std::uint32_t>(lodIndex);
    changed = true;
  }
  explain_row("Which of the LOD meshes above the plant is drawn with.");
  return changed;
}

/// Records `patch` with plant `index` taken out, or with one more at its
/// end when `index` is past the last, as one step of the history.
void execute_foliage_count_edit(runtime::Entity entity,
                                const runtime::FoliagePatchComponent &patch,
                                std::uint32_t index) noexcept {
  ComponentEditSnapshot after{};
  after.foliagePatch = patch;
  runtime::FoliagePatchComponent &edited = after.foliagePatch;
  if (index < edited.instanceCount) {
    for (std::uint32_t i = index + 1U; i < edited.instanceCount; ++i) {
      edited.instances[i - 1U] = edited.instances[i];
    }
    --edited.instanceCount;
    edited.instances[edited.instanceCount] = runtime::FoliageInstance{};
  } else {
    edited.instances[edited.instanceCount] = runtime::FoliageInstance{};
    ++edited.instanceCount;
  }
  execute_component_add(entity, ComponentEditType::FoliagePatch, after);
}

/// The patch's plants, each under a heading with a button that removes it,
/// and one that adds another. A changed value sets `*modified`; adding and
/// removing go through the history from `foliage`, which carries every
/// change this frame made, so then `*modified` is cleared: applying the
/// copy as well would undo the edit just recorded.
void draw_foliage_instances(runtime::Entity entity,
                            runtime::FoliagePatchComponent &foliage,
                            bool *modified) noexcept {
  constexpr auto kMost =
      static_cast<std::uint32_t>(runtime::FoliagePatchComponent::kMaxInstances);
  foliage.instanceCount = std::min(foliage.instanceCount, kMost);
  std::uint32_t edited = kMost;
  for (std::uint32_t i = 0U; i < foliage.instanceCount; ++i) {
    char heading[24] = {};
    std::snprintf(heading, sizeof(heading), "Plant %u",
                  static_cast<unsigned>(i) + 1U);
    ImGui::PushID(static_cast<int>(i));
    if (item_heading(heading, "Remove this plant")) {
      edited = i;
    }
    mark_modified(modified, draw_foliage_instance(foliage.instances[i]));
    ImGui::PopID();
  }
  if ((foliage.instanceCount < kMost) && dashed_button("Add Plant")) {
    edited = foliage.instanceCount;
  }
  if (edited != kMost) {
    execute_foliage_count_edit(entity, foliage, edited);
    *modified = false;
  }
}

} // namespace

void draw_foliage_patch_fields(runtime::Entity entity,
                               runtime::FoliagePatchComponent &foliage,
                               bool editable, bool *modified) noexcept {
  ImGui::BeginDisabled(!editable);
  mark_modified(modified, draw_foliage_meshes(foliage));
  mark_modified(modified, draw_foliage_look(foliage));
  auto plantCount = static_cast<std::int32_t>(foliage.instanceCount);
  if (inspector_slider_int(
          "Plant Count", &plantCount, 0,
          static_cast<std::int32_t>(
              runtime::FoliagePatchComponent::kMaxInstances))) {
    foliage.instanceCount = static_cast<std::uint32_t>(plantCount);
    mark_modified(modified, true);
  }
  explain_row("How many plants the patch has; Plants, below, sets each one.");
  if (section_header("Plants", Symbol::Foliage, false)) {
    draw_foliage_instances(entity, foliage, modified);
  }
  ImGui::EndDisabled();
}

void draw_scene_capture_preview(
    runtime::Entity entity,
    const runtime::SceneCaptureComponent &capture) noexcept {
  // Live preview of the capture output, fitted to the panel width (flipped
  // V to match the GL framebuffer origin, like the viewport).
  const std::int32_t captureSlot =
      editor_session().world->scene_capture_slot_for_entity(entity);
  const std::uint64_t captureTexture =
      (captureSlot >= 0)
          ? imgui_texture_id(renderer::get_scene_capture_texture(
                static_cast<std::size_t>(captureSlot)))
          : 0U;
  if ((captureTexture != 0U) && (capture.width > 0U)) {
    const float availWidth = ImGui::GetContentRegionAvail().x;
    const float aspect =
        static_cast<float>(capture.height) / static_cast<float>(capture.width);
    const ImVec2 previewSize(availWidth, availWidth * aspect);
    ImGui::Image(static_cast<ImTextureID>(captureTexture), previewSize,
                ImVec2(0.0F, 1.0F), ImVec2(1.0F, 0.0F));
  } else {
    quiet_note(capture.enabled ? "What it sees shows here once it has drawn."
                               : "Turn it on to see here what it sees.");
  }
}

namespace {

/// One Add Component menu candidate, gathered from the persistent-component
/// registry so a new registry row appears here without a matching manual
/// branch.
struct AddMenuEntry final {
  ComponentEditType type = ComponentEditType::Transform;
  const char *displayName = nullptr;
  const char *category = "General";
  const char *tooltip = nullptr;
};

/// Each registry component's reflected type name, in ComponentEditType
/// order.
constexpr const char *kComponentTypeNames[] = {
#define ENGINE_ICR_TYPE_NAME(Type, Key, GetFn, AddFn, RemoveFn)                \
  "engine::runtime::" #Type,
    ENGINE_PERSISTENT_COMPONENT_TABLE(ENGINE_ICR_TYPE_NAME)
#undef ENGINE_ICR_TYPE_NAME
};

/// The Inspector metadata row of a registry component type; nullptr when
/// the type has none.
const ComponentMetadata *
component_metadata_for(ComponentEditType type) noexcept {
  const auto index = static_cast<std::size_t>(type);
  return (index < std::size(kComponentTypeNames))
             ? find_component_metadata(kComponentTypeNames[index])
             : nullptr;
}

} // namespace

std::size_t add_component_menu_candidates(runtime::Entity entity,
                                          ComponentEditType *out,
                                          std::size_t capacity) noexcept {
  std::size_t count = 0U;
  // ComponentEditType counts the registry's rows in registry order.
  for (std::size_t i = 0U; i < kComponentEditTypeCount; ++i) {
    const auto editType = static_cast<ComponentEditType>(i);
    const ComponentMetadata *meta = component_metadata_for(editType);
    if ((count < capacity) && !has_component_of_type(editType, entity) &&
        ((meta == nullptr) || (meta->notOfferedReason == nullptr))) {
      out[count++] = editType;
    }
  }
  return count;
}

/// The Add Component entries for `entity`, grouped by category in a
/// stable order so each category draws under one heading, without
/// reordering the registry table itself (its row order is cross-checked
/// against World's type list). Returns how many.
static std::size_t add_menu_entries(runtime::Entity entity,
                                    AddMenuEntry *candidates) noexcept {
  ComponentEditType offered[kComponentEditTypeCount] = {};
  const std::size_t candidateCount =
      add_component_menu_candidates(entity, offered, kComponentEditTypeCount);
  for (std::size_t i = 0U; i < candidateCount; ++i) {
    const ComponentMetadata *meta = component_metadata_for(offered[i]);
    AddMenuEntry &entry = candidates[i];
    entry.type = offered[i];
    entry.displayName = (meta != nullptr) ? meta->displayName : "Component";
    entry.category = (meta != nullptr) ? meta->category : "General";
    entry.tooltip = (meta != nullptr) ? meta->tooltip : nullptr;
  }
  for (std::size_t i = 1U; i < candidateCount; ++i) {
    AddMenuEntry key = candidates[i];
    std::size_t j = i;
    while ((j > 0U) &&
           (std::strcmp(candidates[j - 1U].category, key.category) > 0)) {
      candidates[j] = candidates[j - 1U];
      --j;
    }
    candidates[j] = key;
  }
  return candidateCount;
}

/// How well `name` answers `query`, case aside: 3 when it starts with the
/// query, 2 when one of its words does, 1 when it holds it elsewhere, 0
/// when it does not hold it.
int match_rank(const char *name, const char *query) noexcept {
  if (!core::contains_ignoring_case(name, query)) {
    return 0;
  }
  if (core::starts_with_ignoring_case(name, query)) {
    return 3;
  }
  for (const char *word = std::strchr(name, ' '); word != nullptr;
       word = std::strchr(word + 1, ' ')) {
    if (core::starts_with_ignoring_case(word + 1, query)) {
      return 2;
    }
  }
  return 1;
}

/// Orders `candidates` for the search `query`, as Unity's Add Component
/// lists a search: the ones that answer it first, the better match first
/// and the shorter name first among equals. Returns how many answer it.
std::size_t rank_for_search(AddMenuEntry *candidates, std::size_t count,
                            const char *query) noexcept {
  const auto before = [query](const AddMenuEntry &a,
                              const AddMenuEntry &b) noexcept {
    const int rankA = match_rank(a.displayName, query);
    const int rankB = match_rank(b.displayName, query);
    if (rankA != rankB) {
      return rankA > rankB;
    }
    const std::size_t lengthA = std::strlen(a.displayName);
    const std::size_t lengthB = std::strlen(b.displayName);
    return (lengthA != lengthB) ? (lengthA < lengthB)
                                : (std::strcmp(a.displayName, b.displayName) < 0);
  };
  std::stable_sort(candidates, candidates + count, before);
  std::size_t matches = 0U;
  while ((matches < count) &&
         (match_rank(candidates[matches].displayName, query) > 0)) {
    ++matches;
  }
  return matches;
}

/// The menu's rows: grouped under their categories with no search, the
/// ranked matches flat while searching. Returns the entry chosen by a
/// click, or nullptr.
const AddMenuEntry *draw_add_component_rows(const AddMenuEntry *entries,
                                            std::size_t count,
                                            bool searching) noexcept {
  const AddMenuEntry *chosen = nullptr;
  const char *lastCategory = nullptr;
  for (std::size_t i = 0U; i < count; ++i) {
    const AddMenuEntry &entry = entries[i];
    if (!searching && ((lastCategory == nullptr) ||
                       (std::strcmp(lastCategory, entry.category) != 0))) {
      group_heading(entry.category);
      lastCategory = entry.category;
    }
    if (menu_item(component_symbol(entry.type), entry.displayName)) {
      chosen = &entry;
    }
    if ((entry.tooltip != nullptr) && ImGui::IsItemHovered()) {
      show_tooltip("%s", entry.tooltip);
    }
  }
  return chosen;
}

void draw_add_component_menu(runtime::Entity entity, bool editable) noexcept {
  if (!editable || (editor_session().world == nullptr)) {
    return;
  }
  ImGui::Dummy(ImVec2(0.0F, editor_px(4.0F)));
  if (dashed_button("Add Component")) {
    ImGui::OpenPopup("##addcomp");
  }
  // As wide as its button and up to a dozen rows tall; the rows scroll
  // under the search.
  const float width = ImGui::GetItemRectSize().x;
  const float height = place_menu_by_item(380.0F);
  ImGui::SetNextWindowSize(ImVec2(width, height));
  if (!ImGui::BeginPopup("##addcomp")) {
    return;
  }
  char *filter = editor_session().inspector.addComponentFilter;
  // A search starts empty, with the keyboard in it, each time the menu
  // opens, so typing filters at once.
  if (ImGui::IsWindowAppearing()) {
    filter[0] = '\0';
    ImGui::SetKeyboardFocusHere();
  }
  static_cast<void>(search_field("##addcompfilter", "Search components",
                                 filter,
                                 sizeof(InspectorPanelState::addComponentFilter),
                                 -FLT_MIN));
  AddMenuEntry candidates[kComponentEditTypeCount];
  std::size_t count = add_menu_entries(entity, candidates);
  const bool searching = filter[0] != '\0';
  if (searching) {
    count = rank_for_search(candidates, count, filter);
  }
  ImGui::BeginChild("##addcomp_rows", ImVec2(0.0F, 0.0F),
                    ImGuiChildFlags_NavFlattened);
  const AddMenuEntry *chosen =
      draw_add_component_rows(candidates, count, searching);
  ImGui::EndChild();
  // Enter takes the top match, as Unity's Add Component does.
  if ((chosen == nullptr) && searching && (count > 0U) &&
      (ImGui::IsKeyPressed(ImGuiKey_Enter, false) ||
       ImGui::IsKeyPressed(ImGuiKey_KeypadEnter, false))) {
    chosen = &candidates[0];
  }
  if (chosen != nullptr) {
    execute_component_add(entity, chosen->type,
                          default_component_snapshot(entity, chosen->type));
    ImGui::CloseCurrentPopup();
  } else if (ImGui::IsKeyPressed(ImGuiKey_Escape, false)) {
    ImGui::CloseCurrentPopup();
  }
  ImGui::EndPopup();
}

void draw_add_component_submenu(runtime::Entity entity,
                                bool editable) noexcept {
  const bool usable = editable && (editor_session().world != nullptr);
  if (!begin_menu(Symbol::Plus, "Add Component", usable)) {
    return;
  }
  AddMenuEntry candidates[kComponentEditTypeCount];
  const std::size_t candidateCount = add_menu_entries(entity, candidates);
  // One submenu per category, as Unity's Add Component groups them.
  std::size_t first = 0U;
  while (first < candidateCount) {
    const char *category = candidates[first].category;
    std::size_t end = first;
    while ((end < candidateCount) &&
           (std::strcmp(candidates[end].category, category) == 0)) {
      ++end;
    }
    if (begin_menu(category)) {
      for (std::size_t i = first; i < end; ++i) {
        if (menu_item(component_symbol(candidates[i].type),
                      candidates[i].displayName)) {
          execute_component_add(
              entity, candidates[i].type,
              default_component_snapshot(entity, candidates[i].type));
        }
        if ((candidates[i].tooltip != nullptr) &&
            ImGui::IsItemHovered(ImGuiHoveredFlags_ForTooltip)) {
          show_tooltip("%s", candidates[i].tooltip);
        }
      }
      ImGui::EndMenu();
    }
    first = end;
  }
  ImGui::EndMenu();
}

} // namespace engine::editor
