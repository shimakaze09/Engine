// Draws the Inspector for a multi-entity selection: one section per
// component common to the selection, each reflected field marked when
// the selection disagrees on it, edited through multi_edit's batch
// commands. Holds the section inventory and its compile-time guard.

#include "editor_panels_inspector_multi.h"

#include "imgui.h"

#include <array>
#include <cstddef>
#include <cstring>

#include "editor_component_ops.h"
#include "editor_entity_symbol.h"
#include "editor_facet_controls.h"
#include "editor_facet_properties.h"
#include "editor_inspector_metadata.h"
#include "editor_multi_edit.h"
#include "editor_panels_inspector_generic.h"
#include "editor_session.h"
#include "engine/core/reflect.h"
#include "engine/runtime/world.h"

namespace engine::editor {

namespace {

/// Reflected type names the multi Inspector's per-field editor covers (the
/// same set editor_panels_inspector.cpp routes through
/// draw_reflected_component_fields for a single entity); components with a
/// custom drawer are out of scope for per-field multi-edit and are declared
/// in kMultiEditDeferredTypes below, with a compile-time guard
/// proving the two lists cover the registry exactly.
struct MultiSectionDesc final {
  ComponentEditType type;
  const char *typeName;
  const char *label;
  bool removable;
};

constexpr MultiSectionDesc kMultiSections[] = {
    {ComponentEditType::Transform, kTransformTypeName, "Transform", false},
    {ComponentEditType::RigidBody, kRigidBodyTypeName, "Rigid Body", true},
    {ComponentEditType::Collider, kColliderTypeName, "Collider", true},
    {ComponentEditType::Light, kLightTypeName, "Light", true},
    {ComponentEditType::PointLight, kPointLightTypeName, "Point Light", true},
    {ComponentEditType::SpotLight, kSpotLightTypeName, "Spot Light", true},
    {ComponentEditType::ReflectionProbe, kReflectionProbeTypeName,
     "Reflection Probe", true},
    {ComponentEditType::SpringArm, kSpringArmTypeName, "Spring Arm", true},
    {ComponentEditType::CharacterController, kCharacterControllerTypeName,
     "Character Controller", true},
    {ComponentEditType::NavAgent, kNavAgentTypeName, "Nav Agent", true},
    {ComponentEditType::AudioSource, kAudioSourceTypeName, "Audio Source",
     true},
    {ComponentEditType::ParticleEmitter, kParticleEmitterTypeName,
     "Particle Emitter", true},
    {ComponentEditType::Camera, kCameraTypeName, "Camera", true},
    {ComponentEditType::PostVolume, kPostVolumeTypeName, "Post Volume", true},
    {ComponentEditType::Decal, kDecalTypeName, "Decal", true},
    {ComponentEditType::MeshScatter, kMeshScatterTypeName, "Mesh Scatter",
     true},
    {ComponentEditType::Fog, kFogTypeName, "Fog", true},
};

// Custom-drawer components explicitly deferred from per-field multi-edit;
// declared once so the guard below can prove every
// registry-generated ComponentEditType is either sectioned or deferred.
constexpr ComponentEditType kMultiEditDeferredTypes[] = {
    ComponentEditType::Name,           ComponentEditType::Mesh,
    ComponentEditType::FoliagePatch,   ComponentEditType::Script,
    ComponentEditType::Animation,      ComponentEditType::SceneCapture,
    ComponentEditType::SkyLight,       ComponentEditType::Tags,
    ComponentEditType::NavMeshSurface, ComponentEditType::ScriptProperties,
    ComponentEditType::MaterialSlots,
};

constexpr bool multi_section_row_exists(ComponentEditType type) noexcept {
  for (const MultiSectionDesc &desc : kMultiSections) {
    if (desc.type == type) {
      return true;
    }
  }
  return false;
}

constexpr bool multi_deferred_row_exists(ComponentEditType type) noexcept {
  for (const ComponentEditType deferred : kMultiEditDeferredTypes) {
    if (deferred == type) {
      return true;
    }
  }
  return false;
}

/// Every registry-generated edit type must appear in exactly one of the
/// two lists, so a new persistent component cannot silently be omitted
/// from the multi Inspector the way Camera was.
constexpr bool multi_edit_inventory_complete() noexcept {
  for (std::size_t t = 0U; t < kComponentEditTypeCount; ++t) {
    const auto type = static_cast<ComponentEditType>(t);
    if (multi_section_row_exists(type) == multi_deferred_row_exists(type)) {
      return false;
    }
  }
  return true;
}

static_assert(multi_edit_inventory_complete(),
              "every ComponentEditType needs a kMultiSections row or an "
              "explicit kMultiEditDeferredTypes entry (issue #225)");

/// Draws every reflected field of one common component across the
/// selection: mixed fields get a "(mixed)" label suffix and a shared edit
/// still overwrites every selected entity uniformly (the standard
/// Unity/Unreal multi-edit convention -- editing a mixed field commits one
/// new common value rather than exposing N independent widgets). A
/// removable section's header menu also offers "Remove Component from
/// All", atomic across the selection like the field edit above.
void draw_multi_component_section(const MultiSectionDesc &desc) noexcept {
  const core::TypeDescriptor *typeDesc =
      core::global_type_registry().find_type(desc.typeName);
  if (typeDesc == nullptr) {
    return;
  }
  ComponentEditSnapshot representative{};
  if (!selection_representative_component(desc.type, &representative)) {
    return;
  }
  void *component = component_member_ptr(desc.type, &representative);
  if (component == nullptr) {
    return;
  }

  ImGui::PushID(desc.label);
  const bool open = section_header(desc.label, component_symbol(desc.type));
  const EditorSession &session = editor_session();
  const bool removePressed = draw_component_header_menu(
      session.selectedEntities.data(), session.selectedEntityCount, desc.type,
      true, desc.removable ? "Remove Component from All" : nullptr);
  if (removePressed) {
    static_cast<void>(apply_multi_component_remove(desc.type));
  }
  if (open) {
    begin_card();
    const FieldRows rows = field_rows(*typeDesc, component, false);
    const char *category = nullptr;
    for (std::size_t i = 0U; i < rows.count; ++i) {
      const core::TypeField &field = *rows.fields[i];
      head_field_row(*typeDesc, rows, i, &category);
      const bool mixed =
          selection_field_is_mixed(desc.type, field.offset, field.size);
      // Drag widgets report a change every frame of the drag; the frames
      // are staged and recorded as one command once no item is active.
      if (draw_reflected_field(desc.typeName, field.name, component,
                               mixed ? " (mixed)" : nullptr, false)) {
        static_cast<void>(multi_edit_stage_field(desc.type, field.offset,
                                                 field.size, representative));
      }
    }
    end_card();
  }
  ImGui::PopID();
}

} // namespace

bool multi_edit_section_listed(ComponentEditType type) noexcept {
  return multi_section_row_exists(type);
}

bool multi_edit_type_deferred(ComponentEditType type) noexcept {
  return multi_deferred_row_exists(type);
}

void draw_multi_select_inspector_panel() noexcept {
  const EditorSession &session = editor_session();
  if (session.selectedEntityCount < 2U) {
    return;
  }

  // Deleting the selection is Delete, Edit > Delete or a right-click
  // menu's, as for one entity; the Inspector edits components.
  ImGui::Text("%zu entities selected", session.selectedEntityCount);
  ImGui::Separator();

  const bool editable = world_is_editable();
  if (!editable) {
    ImGui::TextDisabled("Multi-edit is available only while editing "
                        "(Stopped).");
    return;
  }

  std::array<bool, kComponentEditTypeCount> common{};
  compute_selection_common_components(&common);

  bool anyCommon = false;
  for (const MultiSectionDesc &desc : kMultiSections) {
    if (common[static_cast<std::size_t>(desc.type)]) {
      anyCommon = true;
      draw_multi_component_section(desc);
    }
  }
  if (!anyCommon) {
    ImGui::TextDisabled("Selected entities share no editable component.");
  }
  if (multi_edit_has_gesture() && !ImGui::IsAnyItemActive()) {
    multi_edit_commit_gesture();
  }
}

} // namespace engine::editor
