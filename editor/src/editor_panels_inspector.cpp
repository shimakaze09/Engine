// Implements the editor inspector panel: entity identity (Name/Transform),
// a metadata-driven section per persistent component (generic reflected
// fields or a component's custom drawer), and the registry-generated Add
// Component menu. Split out of editor.cpp (REVIEW_FINDINGS A3); the
// per-component field/dispatch code moved out to
// editor_panels_inspector_generic.cpp/editor_panels_inspector_custom.cpp
// to keep this TU an orchestrator, not a growing branch list.

#include "editor_panels_inspector.h"

#include "editor_commands.h"
#include "editor_component_ops.h"
#include "editor_entity_symbol.h"
#include "editor_entity_tags.h"
#include "editor_facet_combos.h"
#include "editor_facet_controls.h"
#include "editor_facet_menus.h"
#include "editor_facet_properties.h"
#include "editor_facet_tooltip.h"
#include "editor_inspector_metadata.h"
#include "editor_inspector_subject.h"
#include "editor_live_edit.h"
#include "editor_multi_edit.h"
#include "editor_panel_windows.h"
#include "editor_panels_asset_details.h"
#include "editor_panels_inspector_custom.h"
#include "editor_panels_inspector_generic.h"
#include "editor_panels_inspector_multi.h"
#include "editor_reference_pickers.h"
#include "editor_script_behaviours.h"
#include "editor_session.h"
#include "editor_theme.h"
#include "engine/core/logging.h"
#include "engine/renderer/command_buffer.h"

#include "engine/runtime/editor_asset_service.h"
#include "engine/runtime/editor_bridge.h"
#include "engine/runtime/mesh_scatter.h"

#include <cstdint>

#if defined(__clang__) && (defined(__x86_64__) || defined(__i386__)) &&        \
    !defined(__PRFCHWINTRIN_H)
#define __PRFCHWINTRIN_H // NOLINT(bugprone-reserved-identifier)
#endif

#include "imgui.h"
#include "imgui_internal.h"

#include <algorithm>
#include <cstddef>
#include <cstdio>
#include <cstring>

namespace engine::editor {

namespace {

/// True while the Inspector's progressive-disclosure Advanced/Debug toggle
/// is on: raw ids/paths and metadata-marked advanced fields become
/// visible. Process-wide like the rest of the panel's static
/// UI state (g_pendingInspectorEdit in editor_commands.cpp).
bool g_showAdvanced = false;

/// Shared capture -> draw -> stage/remove boilerplate for one component
/// section; `drawFn` is `bool(Component&)`. Fields render disabled unless
/// `authoredEditable` (Stopped, routes edits through command history) or
/// `liveEditable` (Playing/Paused with the opt-in live-edit toggle on,
/// routes edits straight to the running world and never touches undo);
/// the remove-component action stays authored-only since removing a
/// component is a structural edit, not a value tweak. A component the
/// entity does not have draws nothing: Add Component offers it, as in
/// Unity, Unreal and Godot.
template <typename Component, typename DrawFn>
void draw_component_section(runtime::Entity entity, ComponentEditType type,
                            const char *sectionLabel,
                            Component ComponentEditSnapshot::*member,
                            bool authoredEditable, bool liveEditable,
                            bool removable, DrawFn &&drawFn) noexcept {
  ComponentEditSnapshot snapshot{};
  if (!capture_component_snapshot(type, entity, &snapshot)) {
    return;
  }
  const Component before = snapshot.*member;
  // A first-touch live edit needs a free baseline slot before it may
  // mutate the world; when the budget is exhausted the
  // fields lock with a reason instead of accepting edits that would
  // silently lose their advertised Revert.
  const bool liveBudgetBlocked =
      liveEditable && !authoredEditable &&
      !has_live_component_edit(entity, type) &&
      (live_edit_baseline_count() >= live_edit_baseline_capacity());
  const bool fieldsEditable =
      authoredEditable || (liveEditable && !liveBudgetBlocked);

  ImGui::PushID(sectionLabel);
  const bool open = section_header(sectionLabel, component_symbol(type));
  const bool removePressed =
      draw_component_header_menu(&entity, 1U, type, authoredEditable,
                                 removable ? "Remove Component" : nullptr);

  bool modified = false;
  if (open) {
    begin_card();
    if (!fieldsEditable) {
      ImGui::BeginDisabled();
    }
    modified = drawFn(snapshot.*member);
    if (!fieldsEditable) {
      ImGui::EndDisabled();
    }
    end_card();
    if (liveBudgetBlocked) {
      char full[128] = {};
      std::snprintf(full, sizeof(full),
                    "%zu components are already changed: revert one, or Stop, "
                    "to change more.",
                    live_edit_baseline_capacity());
      quiet_note(full, ThemeTone::Warning);
    }
    if (liveEditable) {
      draw_live_edit_row(entity, type);
    } else if (!authoredEditable && live_edit_available()) {
      // The author opted in to live edit, but this specific component's
      // caller passed liveEditable=false (a custom-drawer type out of
      // per-field batch/live scope) -- say so instead of leaving the
      // disabled fields unexplained: unsupported fields stay read-only
      // with a reason.
      quiet_note("Live Edit does not reach this component: Stop to edit it.");
    }
  }
  ImGui::PopID();

  if (authoredEditable && removePressed) {
    execute_component_remove(entity, type);
  } else if (authoredEditable && modified) {
    ComponentEditSnapshot beforeSnapshot{};
    beforeSnapshot.*member = before;
    ComponentEditSnapshot afterSnapshot{};
    afterSnapshot.*member = snapshot.*member;
    static_cast<void>(inspector_stage_component_edit(
        entity, type, beforeSnapshot, afterSnapshot));
  } else if (liveEditable && !liveBudgetBlocked && modified) {
    ComponentEditSnapshot afterSnapshot{};
    afterSnapshot.*member = snapshot.*member;
    static_cast<void>(apply_live_component_edit(entity, type, afterSnapshot));
  }
}

/// The Collider section's Shape combo, as one property row: the analytic
/// shapes, then Mesh, which takes the mesh the entity draws. Returns
/// whether the shape changed.
bool draw_collider_shape_combo(runtime::Entity entity,
                               runtime::Collider &c) noexcept {
  // The combo's analytic options come from metadata (the Enum widget
  // kind), where each label's index is its shape; Mesh, a TriMesh of
  // a mesh asset's triangles, follows them. The display-only names
  // cover the two shapes a primitive spawn or import can produce but
  // this combo cannot select into (a convex hull needs provenance
  // only primitive spawns carry, and heightfields are not
  // editor-authorable at all), so an inspected cylinder/pyramid/
  // imported collider still shows its real shape name instead of
  // clamping to the first entry.
  constexpr const char *kFallbackSelectable[] = {"Box", "Sphere",
                                                  "Capsule"};
  const FieldMetadata *meta =
      find_field_metadata("engine::runtime::Collider", "shape");
  const char *const *selectable =
      (meta != nullptr) ? meta->enumLabels : kFallbackSelectable;
  const int selectableCount =
      (meta != nullptr) ? static_cast<int>(meta->enumLabelCount) : 3;

  const int shapeIndex = static_cast<int>(c.shape);
  const char *currentLabel = selectable[0];
  if (c.shape == runtime::ColliderShape::TriMesh) {
    currentLabel = "Mesh";
  } else if (c.shape == runtime::ColliderShape::ConvexHull) {
    currentLabel = "Convex Hull";
  } else if (c.shape == runtime::ColliderShape::Heightfield) {
    currentLabel = "Heightfield";
  } else if ((shapeIndex >= 0) && (shapeIndex < selectableCount)) {
    currentLabel = selectable[shapeIndex];
  }
  bool modified = false;
  begin_property("Shape");
  cap_value_width(kChoiceWidth);
  if (begin_combo(kPropertyValueId, currentLabel)) {
    for (int i = 0; i < selectableCount; ++i) {
      if (choice_item(selectable[i], shapeIndex == i) && (shapeIndex != i)) {
        c.shape = static_cast<runtime::ColliderShape>(i);
        // Only a TriMesh names a mesh.
        c.meshRef = core::AssetRef{};
        modified = true;
      }
    }
    const bool isMesh = (c.shape == runtime::ColliderShape::TriMesh);
    if (choice_item("Mesh", isMesh) && !isMesh) {
      c.shape = runtime::ColliderShape::TriMesh;
      // The mesh the entity draws, as Unity's MeshCollider takes its
      // MeshFilter's: the usual collider for an imported level piece.
      const runtime::MeshComponent *drawn =
          (editor_session().world != nullptr)
              ? editor_session().world->get_mesh_component_ptr(entity)
              : nullptr;
      c.meshRef = (drawn != nullptr) ? drawn->meshRef : core::AssetRef{};
      modified = true;
    }
    ImGui::EndCombo();
  }
  end_property();
  explain_row((meta != nullptr) ? meta->tooltip : nullptr);
  return modified;
}

/// The Collider section's rows: the shape, a Mesh shape's own mesh, then
/// the reflected rows. Returns whether a value changed.
bool draw_collider_fields(runtime::Entity entity,
                          runtime::Collider &c) noexcept {
  bool modified = draw_collider_shape_combo(entity, c);
  if (c.shape == runtime::ColliderShape::TriMesh) {
    // The id is this session's answer for the reference; the picker writes
    // both, and the collider keeps the reference.
    std::uint64_t meshId = runtime::editor_asset_id(c.meshRef);
    modified = draw_asset_reference_picker("Mesh", content::AssetTypeTag::Mesh,
                                           &meshId, &c.meshRef) ||
               modified;
    explain_row("The mesh whose triangles are the shape.");
    quiet_note("Only for what never moves: a body that moves ignores it.");
  }
  return draw_reflected_component_fields("engine::runtime::Collider", &c,
                                         g_showAdvanced, "Shape") ||
         modified;
}

/// Whether a section's fields take authored edits, live edits, both or
/// neither (draw_component_section).
struct SectionAccess final {
  bool authored = false;
  bool live = false;
};

/// A removable section the generic reflected rows of `typeName` draw
/// whole, with no custom widget.
template <typename Component>
void draw_reflected_section(runtime::Entity entity, ComponentEditType type,
                            const char *sectionLabel,
                            Component ComponentEditSnapshot::*member,
                            const char *typeName,
                            SectionAccess access) noexcept {
  draw_component_section(entity, type, sectionLabel, member, access.authored,
                         access.live, true, [typeName](Component &c) {
                           return draw_reflected_component_fields(
                               typeName, &c, g_showAdvanced);
                         });
}

/// A light's Culling Mask row, the render layers it lights; `*modified`
/// is set when it changed.
void draw_light_mask(std::uint32_t &mask, bool *modified) noexcept {
  draw_layer_mask_field("Culling Mask", mask, modified, LayerNameSet::Render);
  explain_row("The render layers the light falls on.");
}

/// The directional-or-point Light section: its type, its reflected rows
/// and the render layers it lights.
void draw_light_section(runtime::Entity entity, SectionAccess access) noexcept {
  draw_component_section(
      entity, ComponentEditType::Light, "Light", &ComponentEditSnapshot::light,
      access.authored, access.live, true, [](runtime::LightComponent &c) {
        bool modified = draw_light_type_combo(c);
        modified = draw_reflected_component_fields(
                       "engine::runtime::LightComponent", &c, g_showAdvanced) ||
                   modified;
        draw_light_mask(c.cullingMask, &modified);
        return modified;
      });
}

/// A point or spot light section: the reflected rows of `typeName`, then
/// the render layers the light lights.
template <typename Component>
void draw_masked_light_section(runtime::Entity entity, ComponentEditType type,
                               const char *sectionLabel,
                               Component ComponentEditSnapshot::*member,
                               const char *typeName,
                               SectionAccess access) noexcept {
  draw_component_section(
      entity, type, sectionLabel, member, access.authored, access.live, true,
      [typeName](Component &c) {
        bool modified =
            draw_reflected_component_fields(typeName, &c, g_showAdvanced);
        draw_light_mask(c.cullingMask, &modified);
        return modified;
      });
}

/// The sections of the views that render the scene off screen, the
/// Reflection Probe and the Scene Capture, each with its culling mask.
void draw_offscreen_view_sections(runtime::Entity entity, bool authoredEditable,
                                  bool liveEditable) noexcept {
  draw_component_section(
      entity, ComponentEditType::ReflectionProbe, "Reflection Probe",
      &ComponentEditSnapshot::reflectionProbe, authoredEditable, liveEditable,
      true, [](runtime::ReflectionProbeComponent &c) {
        bool changed = draw_reflected_component_fields(
            "engine::runtime::ReflectionProbeComponent", &c, g_showAdvanced);
        draw_layer_mask_field("Culling Mask", c.cullingMask, &changed,
                              LayerNameSet::Render);
        explain_row("The render layers the probe captures.");
        // A probe keeps what it saw when it baked; moving it or changing
        // its settings bakes it again, and this covers a changed scene.
        if (value_button("Bake")) {
          renderer::request_reflection_probe_bake();
        }
        show_item_tooltip("Captures every reflection probe again, after the "
                          "scene around them has changed");
        return changed;
      });

  draw_component_section(
      entity, ComponentEditType::SceneCapture, "Scene Capture",
      &ComponentEditSnapshot::sceneCapture, authoredEditable, false, true,
      [entity](runtime::SceneCaptureComponent &c) {
        bool modified = draw_reflected_component_fields(
            "engine::runtime::SceneCaptureComponent", &c, g_showAdvanced);
        draw_layer_mask_field("Culling Mask", c.cullingMask, &modified,
                              LayerNameSet::Render);
        explain_row("The render layers the capture draws, so that a mirror "
                    "can leave out the player's own body.");
        draw_scene_capture_preview(entity, c);
        return modified;
      });
}

/// The sections that set how the whole scene looks: the Sky Light, the
/// Post Volume and the Fog; all Stop-only.
void draw_scene_look_sections(runtime::Entity entity,
                              bool authoredEditable) noexcept {
  draw_component_section(
      entity, ComponentEditType::SkyLight, "Sky Light",
      &ComponentEditSnapshot::skyLight, authoredEditable, false, true,
      [authoredEditable](runtime::SkyLightComponent &c) {
        return draw_sky_light_component_fields(c, authoredEditable);
      });

  draw_component_section(
      entity, ComponentEditType::PostVolume, "Post Volume",
      &ComponentEditSnapshot::postVolume, authoredEditable, false, true,
      [](runtime::PostVolumeComponent &c) {
        std::uint64_t profileId = runtime::editor_asset_id(c.profileRef);
        const bool picked = draw_asset_reference_picker(
            "Post Profile", content::AssetTypeTag::PostProfile, &profileId,
            &c.profileRef);
        explain_row("How the picture looks while the camera is in the volume: "
                    "its exposure, colors and effects.");
        return draw_reflected_component_fields(kPostVolumeTypeName, &c,
                                               g_showAdvanced) ||
               picked;
      });
  draw_component_section(entity, ComponentEditType::Fog, "Fog",
                         &ComponentEditSnapshot::fog, authoredEditable, false,
                         true, [](runtime::FogComponent &c) {
                           return draw_reflected_component_fields(
                               kFogTypeName, &c, g_showAdvanced);
                         });
}

/// A Mesh Scatter's rows, and past the copies every device draws, what the
/// rest of them need. Returns whether a value changed.
bool draw_mesh_scatter_fields(runtime::MeshScatterComponent &c) noexcept {
  bool modified = draw_asset_reference_picker(
      "Mesh", content::AssetTypeTag::Mesh, &c.meshAssetId, &c.meshRef);
  explain_row("The mesh it places many copies of.");
  modified =
      draw_asset_reference_picker("Material", content::AssetTypeTag::Material,
                                  &c.materialAssetId, &c.materialRef) ||
      modified;
  explain_row("What the copies look like.");
  modified = draw_reflected_component_fields(kMeshScatterTypeName, &c,
                                             g_showAdvanced) ||
             modified;
  draw_layer_mask_field("Render Layers", c.layers, &modified,
                        LayerNameSet::Render);
  explain_row("The layers the copies are on. A camera or a light leaves out "
              "the ones its Culling Mask does.");
  if (c.count > runtime::kMeshScatterCpuInstances) {
    char note[192] = {};
    std::snprintf(note, sizeof(note),
                  "Copies past %u are drawn only with an opaque, Physically "
                  "Based material, on a graphics card with compute shaders.",
                  static_cast<unsigned>(runtime::kMeshScatterCpuInstances));
    quiet_note(note);
  }
  return modified;
}

/// The Decal and the Mesh Scatter, which put a material or a mesh on
/// screen beside the entity's own Mesh; both are asset picks, so
/// Stop-only. The pickers write each id with its reference, so a new pick
/// is never left bound to the previous asset.
void draw_projected_sections(runtime::Entity entity,
                             bool authoredEditable) noexcept {
  draw_component_section(
      entity, ComponentEditType::Decal, "Decal", &ComponentEditSnapshot::decal,
      authoredEditable, false, true, [](runtime::DecalComponent &c) {
        bool modified = draw_asset_reference_picker(
            "Material", content::AssetTypeTag::Material, &c.materialAssetId,
            &c.materialRef);
        explain_row("What it puts on the surfaces, such as a sign or a "
                    "stain.");
        modified = draw_reflected_component_fields(kDecalTypeName, &c,
                                                   g_showAdvanced) ||
                   modified;
        draw_layer_mask_field("Render Layers", c.layers, &modified,
                              LayerNameSet::Render);
        explain_row("The surfaces it covers: those on one of these layers.");
        return modified;
      });
  draw_component_section(entity, ComponentEditType::MeshScatter, "Mesh Scatter",
                         &ComponentEditSnapshot::meshScatter, authoredEditable,
                         false, true, [](runtime::MeshScatterComponent &c) {
                           return draw_mesh_scatter_fields(c);
                         });
}

/// The sections that put a surface on screen: the Mesh, under it the
/// Material Slots of its sections past the first, then the Decal and the
/// Mesh Scatter; all are asset picks, so Stop-only.
void draw_mesh_sections(runtime::Entity entity,
                        bool authoredEditable) noexcept {
  draw_component_section(
      entity, ComponentEditType::Mesh, "Mesh", &ComponentEditSnapshot::mesh,
      authoredEditable, false, true,
      [entity, authoredEditable](runtime::MeshComponent &c) {
        return draw_mesh_component_fields(entity, c, authoredEditable);
      });
  draw_component_section(
      entity, ComponentEditType::MaterialSlots, "Material Slots",
      &ComponentEditSnapshot::materialSlots, authoredEditable, false, true,
      [authoredEditable](runtime::MaterialSlotsComponent &c) {
        return draw_material_slots_fields(c, authoredEditable);
      });
  draw_projected_sections(entity, authoredEditable);
}

/// Renders every non-identity persistent-component section. One row per
/// registry entry except Name and Transform (drawn separately above as
/// entity identity); the count assert below fails the build if a new
/// registry row is not also added here, matching the ledger the ADD
/// COMPONENT menu already keeps generically. `liveEditable` (Playing/Paused
/// with the live-edit toggle on) reaches the sections whose settings the
/// running game reads as it goes, a body's, a light's or a sound's; one
/// that says what is drawn or run, or holds a list (Mesh, Foliage Patch,
/// Script, Animation, the scene's look), passes false for it: it is read
/// only during play and says so.
void draw_component_sections(runtime::Entity entity, bool authoredEditable,
                             bool liveEditable) noexcept {
  const SectionAccess access{authoredEditable, liveEditable};
  draw_reflected_section(entity, ComponentEditType::RigidBody, "Rigid Body",
                         &ComponentEditSnapshot::rigidBody, kRigidBodyTypeName,
                         access);

  draw_component_section(entity, ComponentEditType::Collider, "Collider",
                         &ComponentEditSnapshot::collider, authoredEditable,
                         liveEditable, true, [entity](runtime::Collider &c) {
                           return draw_collider_fields(entity, c);
                         });

  draw_light_section(entity, access);

  draw_scene_look_sections(entity, authoredEditable);

  draw_mesh_sections(entity, authoredEditable);

  draw_component_section(
      entity, ComponentEditType::FoliagePatch, "Foliage Patch",
      &ComponentEditSnapshot::foliagePatch, authoredEditable, false, true,
      [entity, authoredEditable](runtime::FoliagePatchComponent &c) {
        bool modified = false;
        draw_foliage_patch_fields(entity, c, authoredEditable, &modified);
        return modified;
      });

  draw_masked_light_section(entity, ComponentEditType::PointLight,
                            "Point Light", &ComponentEditSnapshot::pointLight,
                            kPointLightTypeName, access);
  draw_masked_light_section(entity, ComponentEditType::SpotLight, "Spot Light",
                            &ComponentEditSnapshot::spotLight,
                            kSpotLightTypeName, access);

  draw_offscreen_view_sections(entity, authoredEditable, liveEditable);

  draw_component_section(entity, ComponentEditType::Script, "Script",
                         &ComponentEditSnapshot::script, authoredEditable,
                         false, true, [entity](runtime::ScriptComponent &c) {
                           return draw_script_behaviour_list(entity, c);
                         });

  draw_component_section(entity, ComponentEditType::Animation,
                         "Animation", &ComponentEditSnapshot::animation,
                         authoredEditable, false, true,
                         [](runtime::AnimationComponent &c) {
                           return draw_animation_component_fields(c);
                         });

  draw_component_section(
      entity, ComponentEditType::NavMeshSurface, "Nav Mesh Surface",
      &ComponentEditSnapshot::navMeshSurface, authoredEditable, false, true,
      [entity, authoredEditable](runtime::NavMeshSurfaceComponent &c) {
        return draw_nav_mesh_surface_fields(entity, c, authoredEditable);
      });

  draw_reflected_section(
      entity, ComponentEditType::CharacterController, "Character Controller",
      &ComponentEditSnapshot::characterController,
      kCharacterControllerTypeName, access);

  draw_component_section(
      entity, ComponentEditType::AudioSource, "Audio Source",
      &ComponentEditSnapshot::audioSource, authoredEditable, liveEditable, true,
      [entity](runtime::AudioSourceComponent &c) {
        return draw_audio_source_fields(entity, c, g_showAdvanced);
      });

  draw_component_section(
      entity, ComponentEditType::ParticleEmitter, "Particle Emitter",
      &ComponentEditSnapshot::particleEmitter, authoredEditable, liveEditable,
      true, [](runtime::ParticleEmitterComponent &c) {
        return draw_particle_emitter_fields(c, g_showAdvanced);
      });

  draw_reflected_section(entity, ComponentEditType::NavAgent, "Nav Agent",
                         &ComponentEditSnapshot::navAgent, kNavAgentTypeName,
                         access);

  draw_reflected_section(entity, ComponentEditType::SpringArm, "Spring Arm",
                         &ComponentEditSnapshot::springArm, kSpringArmTypeName,
                         access);

  draw_component_section(
      entity, ComponentEditType::Camera, "Camera",
      &ComponentEditSnapshot::camera, authoredEditable, liveEditable, true,
      [entity](runtime::CameraComponent &c) {
        return draw_camera_fields(entity, c, g_showAdvanced);
      });
}
// 24 sections above cover every registry row except Name, Tags,
// ScriptProperties and Transform; Name and Tags are rows under the entity
// header, and the Script section draws the script's properties.
static_assert(kComponentEditTypeCount == 28U,
              "a new persistent-component registry row needs both a section "
              "in draw_component_sections and an entry in "
              "editor_inspector_metadata's ComponentMetadata table");

/// The menu a right-click on the Inspector's empty space opens: Add
/// Component, and Paste Component As New, enabled only while the component
/// clipboard holds a component this entity lacks, as Unity's Inspector
/// offers it. A component's own menu opens on its header.
void draw_inspector_space_menu(runtime::Entity entity, bool editable) noexcept {
  // A row's label is no item to ImGui, so where the row has opened a menu
  // of its own this one stays closed.
  if (!ImGui::BeginPopupContextWindow(
          "inspector_space_menu",
          ImGuiPopupFlags_MouseButtonRight | ImGuiPopupFlags_NoOpenOverItems |
              ImGuiPopupFlags_NoOpenOverExistingPopup)) {
    return;
  }
  draw_add_component_submenu(entity, editable);
  ComponentEditType copied = ComponentEditType::Transform;
  const bool canPaste = editable && component_clipboard_type(&copied) &&
                        !has_component_of_type(copied, entity);
  if (menu_item("Paste Component As New", nullptr, false, canPaste)) {
    static_cast<void>(execute_component_paste_as_new(&entity, 1U));
  }
  ImGui::EndPopup();
}

} // namespace

void draw_live_edit_row(runtime::Entity entity,
                        ComponentEditType type) noexcept {
  if (!has_live_component_edit(entity, type)) {
    return;
  }
  quiet_note("Changed while playing.", ThemeTone::Warning);
  // Re-queueing an already-queued pair replaces in place and never
  // allocates, so only a first-time queue request is blocked by a full
  // queue; the disabled button plus the reason line below make the failed
  // state actionable instead of a silently ignored click.
  const bool alreadyQueued = has_pending_apply_to_authored(entity, type);
  const bool queueFull =
      pending_apply_to_authored_count() >= pending_apply_to_authored_capacity();
  const bool canQueue = alreadyQueued || !queueFull;
  ImGui::BeginDisabled(!canQueue);
  if (ImGui::Button("Apply to Scene") &&
      !queue_apply_to_authored(entity, type)) {
    core::log_message(core::LogLevel::Warning, "editor",
                      "apply-to-authored request failed; edit not queued");
  }
  ImGui::EndDisabled();
  show_item_tooltip("Keeps the values as they are now: Stop writes them to "
                    "the scene");
  ImGui::SameLine();
  if (ImGui::Button("Revert")) {
    static_cast<void>(revert_live_component_edit(entity, type));
  }
  show_item_tooltip("Puts back the values from before the change");
  if (has_pending_apply_to_authored(entity, type)) {
    quiet_note("Stop will write the values last applied to the scene.");
    if (ImGui::Button("Cancel Apply")) {
      cancel_apply_to_authored(entity, type);
    }
  }
  if (!canQueue) {
    char full[128] = {};
    std::snprintf(full, sizeof(full),
                  "%zu components already wait to be applied: Stop to apply "
                  "them, or cancel one.",
                  pending_apply_to_authored_capacity());
    quiet_note(full, ThemeTone::Warning);
  }
}

namespace {

/// The header's badge: the entity's symbol on a raised rounded square,
/// `side` pixels, at the cursor.
void draw_entity_badge(runtime::Entity entity, float side) noexcept {
  const ImVec2 min = ImGui::GetCursorScreenPos();
  ImGui::Dummy(ImVec2(side, side));
  ImDrawList *list = ImGui::GetWindowDrawList();
  const ThemeTokens &t = current_theme_tokens();
  const float rounding = ImGui::GetStyle().FrameRounding;
  const ImVec2 max(min.x + side, min.y + side);
  list->AddRectFilled(min, max, theme_color_u32(t.raised), rounding);
  list->AddRect(min, max, theme_color_u32(t.hairline), rounding);
  const float glyph = side * 0.5F;
  draw_symbol(list,
              entity_type_symbol(
                  entity_type_facts(*editor_session().world, entity)),
              ImVec2(min.x + ((side - glyph) * 0.5F),
                     min.y + ((side - glyph) * 0.5F)),
              glyph, theme_color_u32(t.icon));
}

/// The name, in the title face, as a field that reads as text until it is
/// hovered or typed in. The name is entity identity, not a removable
/// behaviour: it can be edited but never deleted from the Inspector, and
/// renaming stays authored-only, outside live edit. An entity with no name
/// offers + Name.
void draw_entity_name(runtime::Entity entity, float width,
                      bool authoredEditable) noexcept {
  runtime::NameComponent name{};
  const bool hasName =
      editor_session().world->get_name_component(entity, &name);
  ImGui::BeginDisabled(!authoredEditable);
  if (!hasName) {
    if (ImGui::Button("+ Name", ImVec2(width, 0.0F)) && authoredEditable) {
      execute_component_add(
          entity, ComponentEditType::Name,
          default_component_snapshot(entity, ComponentEditType::Name));
    }
    ImGui::EndDisabled();
    return;
  }
  const runtime::NameComponent before = name;
  push_title_font(1.15F);
  ImGui::PushStyleColor(ImGuiCol_FrameBg, theme_color_vec4(0x00000000U));
  ImGui::SetNextItemWidth(width);
  const bool changed = ImGui::InputTextWithHint("##Name", "Name", name.name,
                                                sizeof(name.name));
  const float shown = width - (ImGui::GetStyle().FramePadding.x * 2.0F);
  const bool cut = ImGui::CalcTextSize(name.name).x > shown;
  ImGui::PopStyleColor();
  pop_title_font();
  ImGui::EndDisabled();
  if (cut && !ImGui::IsItemActive()) {
    show_item_tooltip("%s", name.name);
  }
  if (authoredEditable && changed) {
    ComponentEditSnapshot from{};
    from.name = before;
    ComponentEditSnapshot to{};
    to.name = name;
    static_cast<void>(inspector_stage_component_edit(
        entity, ComponentEditType::Name, from, to));
  }
}

/// What the header says under the name, `width` pixels wide: what the
/// entity is, unless its name already does, and how many children it has.
/// A line too long is cut, and whole on hover.
void draw_entity_subtitle(runtime::Entity entity, float width) noexcept {
  runtime::World &world = *editor_session().world;
  std::size_t children = 0U;
  world.for_each_child(entity,
                       [&children](runtime::Entity) noexcept { ++children; });
  const char *what = entity_type_name(entity_type_facts(world, entity));
  runtime::NameComponent name{};
  if (world.get_name_component(entity, &name) &&
      (std::strcmp(name.name, what) == 0)) {
    what = "Entity";
  }
  char text[96] = {};
  if (children == 0U) {
    std::snprintf(text, sizeof(text), "%s", what);
  } else {
    // The middle dot as its UTF-8 bytes, so every compiler reads it alike.
    std::snprintf(text, sizeof(text), "%s  \xC2\xB7  %zu %s", what, children,
                  (children == 1U) ? "child" : "children");
  }
  const ImVec2 at = ImGui::GetCursorScreenPos();
  const float room = std::max(width, 1.0F);
  ImGui::Dummy(ImVec2(room, ImGui::GetFontSize()));
  static_cast<void>(
      draw_cut_text(text, nullptr, at, at.x + room,
                    ImGui::GetStyleColorVec4(ImGuiCol_TextDisabled)));
  if (ImGui::CalcTextSize(text).x > room) {
    show_item_tooltip("%s", text);
  }
}

/// The Inspector's header, as Unity's opens with the object's icon and
/// name: a badge with the entity's symbol, the name over what it is, and
/// the Advanced toggle at the row's end.
void draw_entity_header(runtime::Entity entity,
                        bool authoredEditable) noexcept {
  const ImGuiStyle &style = ImGui::GetStyle();
  const float frame = ImGui::GetFrameHeight();
  draw_entity_badge(entity, (frame * 2.0F) - editor_px(4.0F));
  ImGui::SameLine();
  ImGui::BeginGroup();
  const float width =
      ImGui::GetContentRegionAvail().x - frame - style.ItemSpacing.x;
  draw_entity_name(entity, width, authoredEditable);
  ImGui::SetCursorPosX(ImGui::GetCursorPosX() + style.FramePadding.x);
  draw_entity_subtitle(entity, width - style.FramePadding.x);
  ImGui::EndGroup();
  SymbolButton advanced{};
  advanced.id = "##advanced";
  advanced.symbol = Symbol::Eye;
  advanced.tooltip = "Advanced: show raw ids, paths and simulation state";
  advanced.on = g_showAdvanced;
  ImGui::SameLine();
  if (symbol_button(advanced)) {
    g_showAdvanced = !g_showAdvanced;
  }
  ImGui::Dummy(ImVec2(0.0F, editor_px(4.0F)));
}

/// The card above a playing world's entity saying its values are the
/// running ones, with the opt-in Live Edit switch.
void draw_play_state_banner() noexcept {
  EditorSession &session = editor_session();
  begin_card();
  ImGui::TextColored(theme_tone_color(ThemeTone::Info), "%s",
                     (session.playState == PlayState::Paused) ? "Paused"
                                                              : "Playing");
  ImGui::TextDisabled("%s", session.liveEditEnabled
                                ? "Edits change the running game. Stop drops "
                                  "them unless they are applied to the scene."
                                : "These are the running game's values. Turn "
                                  "on Live Edit to change them.");
  static_cast<void>(switch_row("Live Edit", &session.liveEditEnabled));
  end_card();
  ImGui::Dummy(ImVec2(0.0F, editor_px(4.0F)));
}

/// Advanced's two rows: how the running world and the scene file each name
/// the entity.
void draw_entity_ids(runtime::Entity entity) noexcept {
  char text[48] = {};
  std::snprintf(text, sizeof(text), "%u, generation %u",
                static_cast<unsigned>(entity.index),
                static_cast<unsigned>(entity.generation));
  text_row("Entity Index", text);
  explain_row("The object's place in the open world, which may be another the "
              "next time; the generation tells it from what stood there "
              "before.");
  std::snprintf(
      text, sizeof(text), "%u",
      static_cast<unsigned>(editor_session().world->persistent_id(entity)));
  text_row("Persistent Id", text);
  explain_row("The number the scene file knows the object by.");
}

/// Empty space below Add Component, as Unity's Inspector keeps, where a
/// right-click opens the Inspector's own menu: what the panel has left
/// where it all fits, so the space alone never makes it scroll, and a row's
/// height and more below a list that scrolls anyway.
void draw_end_room() noexcept {
  const float most = editor_px(48.0F);
  const float left = ImGui::GetContentRegionAvail().y;
  const bool fits = left >= editor_px(16.0F);
  ImGui::Dummy(ImVec2(0.0F, fits ? std::min(left, most) : most));
}

/// One selected entity's header, tags, sections and Add Component button.
void draw_entity_inspector(runtime::Entity entity) noexcept {
  // authoredEditable: Stopped, edits route through command history as
  // usual. liveEditable: Playing/Paused with the opt-in live-edit toggle
  // on -- edits write straight to the running world and
  // never touch undo/dirty state. The two are mutually exclusive (Stopped
  // implies liveEditable is false) so callers never need to pick between
  // them for a single field.
  const bool authoredEditable = world_is_editable();
  const bool liveEditable = !authoredEditable && live_edit_available();
  if (editor_session().playState != PlayState::Stopped) {
    draw_play_state_banner();
  }

  draw_entity_header(entity, authoredEditable);
  draw_entity_tags_row(entity, authoredEditable);

  // Deleting is an edit of the scene, not of the entity's components, so
  // the Inspector offers no button for it, as Unity's does not: Delete,
  // Edit > Delete and the Entities panel's and Scene view's right-click
  // menus delete the selection.
  if (g_showAdvanced) {
    draw_entity_ids(entity);
  }

  // Transform is entity identity (position/axis): editable in place but
  // never removable from the inspector, matching the empty-object mental
  // model -- routed through the generic drawer so Rotation gets the
  // EulerDegrees widget like every other reflected Quat field. Transform
  // is in live-edit scope (tuning a playing actor's pose is the canonical
  // use case).
  draw_component_section(
      entity, ComponentEditType::Transform, "Transform",
      &ComponentEditSnapshot::transform, authoredEditable, liveEditable,
      false,
      [](runtime::Transform &c) {
        return draw_reflected_component_fields("engine::runtime::Transform",
                                               &c, g_showAdvanced);
      });

  draw_component_sections(entity, authoredEditable, liveEditable);

  draw_add_component_menu(entity, authoredEditable);
  draw_end_room();
  draw_inspector_space_menu(entity, authoredEditable);

  if (inspector_has_pending_edit() && !ImGui::IsAnyItemActive()) {
    inspector_commit_pending_edit();
  }
}

/// The Inspector's contents for the selection: the multi-selection's, the
/// selected entity's, or a line saying nothing is selected.
void draw_inspector_contents() noexcept {
  if (editor_session().worldRestoreFailed) {
    ImGui::TextColored(theme_tone_color(ThemeTone::Danger),
                       "Scene restore failed on Stop.");
    ImGui::TextWrapped("The play world is kept. Use File > Save As to "
                       "export it, or File > New Scene or Open Scene to "
                       "replace it.");
    ImGui::Separator();
  }

  // An asset chosen in the Assets panel is the selection, as in Unity:
  // choosing it cleared the entities, so a pending entity edit commits.
  if (editor_session().selectedAssetPath[0] != '\0') {
    inspector_commit_pending_edit();
    multi_edit_commit_gesture();
    draw_asset_inspector(editor_session().selectedAssetPath);
    return;
  }

  // Multi-selection: common components across every selected
  // entity, mixed-value fields flagged, batch edits as one undoable
  // command. A pending single-entity gesture from before the selection
  // grew must still commit instead of being silently dropped.
  if (editor_session().selectedEntityCount > 1U) {
    inspector_commit_pending_edit();
    draw_multi_select_inspector_panel();
    return;
  }
  // A multi-selection drag whose selection shrank commits the same way.
  multi_edit_commit_gesture();

  const runtime::Entity entity = selected_entity();
  if ((editor_session().world == nullptr) ||
      (entity == runtime::kInvalidEntity)) {
    inspector_commit_pending_edit();
    empty_state(Symbol::Info, "Nothing selected",
                "Select an entity in the Scene view or the Entities panel, "
                "or a file in Assets, to see and edit it here.");
    return;
  }
  draw_entity_inspector(entity);
}

/// Names what the Inspector shows: the selected asset by its path, else the
/// primary entity by its persistent id and whether others are selected with
/// it; 0 for nothing.
std::uint32_t shown_key() noexcept {
  const EditorSession &session = editor_session();
  if (session.selectedAssetPath[0] != '\0') {
    return ImHashStr(session.selectedAssetPath);
  }
  const runtime::Entity entity = selected_entity();
  if ((session.world == nullptr) || (entity == runtime::kInvalidEntity)) {
    return 0U;
  }
  const runtime::PersistentId id = session.world->persistent_id(entity);
  return ImHashData(&id, sizeof(id),
                    (session.selectedEntityCount > 1U) ? 2U : 1U);
}

/// Scrolls the panel, which draws next, back to its top when it is about to
/// show something else than in the last frame.
void start_new_selection_at_top() noexcept {
  InspectorPanelState &state = editor_session().inspector;
  const std::uint32_t key = shown_key();
  if (panel_shown(EditorPanel::Inspector) && (state.shownKey != key)) {
    state.shownKey = key;
    ImGui::SetNextWindowScroll(ImVec2(0.0F, 0.0F));
  }
}

} // namespace

void draw_inspector_panel() noexcept {
  // What was typed for the last selection goes to it before the panel
  // turns to another.
  const InspectorSubject subject;
  start_new_selection_at_top();
  if (!begin_panel(EditorPanel::Inspector)) {
    return;
  }
  // Every line of text wraps at the panel's edge, so a note under a
  // section never runs past it however narrow the panel is docked.
  ImGui::PushTextWrapPos(0.0F);
  draw_inspector_contents();
  ImGui::PopTextWrapPos();
  note_inspector_field();
  ImGui::End();
}

} // namespace engine::editor
