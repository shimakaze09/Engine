// Implements the Inspector's generic, metadata-driven reflected-field
// drawer declared in editor_panels_inspector_generic.h.

#include "editor_panels_inspector_generic.h"

#if defined(__clang__) && (defined(__x86_64__) || defined(__i386__)) &&        \
    !defined(__PRFCHWINTRIN_H)
#define __PRFCHWINTRIN_H // NOLINT(bugprone-reserved-identifier)
#endif

#include "imgui.h"

#include <algorithm>
#include <cmath>
#include <cstdio>
#include <cstring>

#include "editor_inspector_metadata.h"
#include "editor_facet_controls.h"
#include "editor_inspector_widgets.h"
#include "editor_session.h"
#include "engine/core/reflect.h"
#include "engine/math/vec2.h"
#include "engine/math/vec3.h"
#include "engine/math/vec4.h"

namespace engine::editor {

namespace {

constexpr float kRadToDeg = 180.0F / 3.14159265358979323846F;
constexpr float kDegToRad = 3.14159265358979323846F / 180.0F;

void mark_modified(bool *modified, bool changed) noexcept {
  if ((modified != nullptr) && changed) {
    *modified = true;
  }
}

/// Resolves the label the widget should show: the field name unless
/// metadata supplies a friendlier display name.
/// The field's metadata name, or its C++ name as a label reads, written
/// into `scratch`.
const char *display_label(const core::TypeField &field,
                          const FieldMetadata *meta, char *scratch,
                          std::size_t scratchSize) noexcept {
  if ((meta != nullptr) && (meta->displayName != nullptr)) {
    return meta->displayName;
  }
  nice_label(field.name, scratch, scratchSize);
  return scratch;
}

/// Appends an arbitrary caller-supplied suffix (the multi Inspector's
/// " (mixed)") to a label into a caller-owned scratch buffer; returns the
/// label unchanged when there is no suffix.
const char *label_with_suffix(const char *label, const char *suffix,
                              char *scratch, std::size_t scratchSize) noexcept {
  if (suffix == nullptr) {
    return label;
  }
  std::snprintf(scratch, scratchSize, "%s%s", label, suffix);
  return scratch;
}

/// The category a field is listed under: its metadata's, or "General".
const char *field_category(const core::TypeDescriptor &desc,
                           const core::TypeField &field) noexcept {
  const FieldMetadata *meta = find_field_metadata(desc.name, field.name);
  return ((meta != nullptr) && (meta->category != nullptr)) ? meta->category
                                                            : "General";
}

void draw_tooltip(const FieldMetadata *meta) noexcept {
  if ((meta != nullptr) && (meta->tooltip != nullptr) &&
      ImGui::IsItemHovered()) {
    ImGui::SetTooltip("%s", meta->tooltip);
  }
}

void draw_vec2_field(const char *label, math::Vec2 &value,
                     bool *modified) noexcept {
  mark_modified(modified, inspector_input_floats(label, &value.x, 2,
                                                 ComponentLetters::Xyzw));
}

void draw_vec3_field(const char *label, math::Vec3 &value,
                     bool *modified) noexcept {
  mark_modified(modified, inspector_input_floats(label, &value.x, 3,
                                                 ComponentLetters::Xyzw));
}

void draw_vec4_field(const char *label, math::Vec4 &value,
                     bool *modified) noexcept {
  mark_modified(modified, inspector_input_floats(label, &value.x, 4,
                                                 ComponentLetters::Xyzw));
}

void draw_quat_raw_field(const char *label, math::Quat &value,
                         bool *modified) noexcept {
  mark_modified(modified, inspector_input_floats(label, &value.x, 4,
                                                 ComponentLetters::Xyzw));
}

/// Draws a Vec3 as three Drag/Slider floats (metadata-opted widgets) rather
/// than the raw x/y/z text trio.
void draw_vec3_ranged_field(const char *label, math::Vec3 &value,
                            const FieldMetadata &meta,
                            bool *modified) noexcept {
  const float speed = (meta.speed > 0.0F) ? meta.speed : 0.1F;
  const bool ranged = meta.max > meta.min;
  bool changed = false;
  if (meta.widget == InspectorWidget::Slider && ranged) {
    changed = inspector_slider_float3(label, &value.x, meta.min, meta.max);
  } else {
    changed =
        inspector_drag_float3(label, &value.x, speed, meta.min, meta.max);
  }
  mark_modified(modified, changed);
}

/// Draws one radian-valued float field in degrees (SpotLight cone angles,
/// SceneCapture field of view); converts on both read and write.
void draw_angle_degrees_field(const char *label, float &radians,
                              const FieldMetadata &meta,
                              bool *modified) noexcept {
  float degrees = radians * kRadToDeg;
  const bool ranged = meta.max > meta.min;
  bool changed = false;
  if (ranged) {
    changed =
        inspector_slider_float(label, &degrees, meta.min, meta.max, "%.1f");
  } else {
    const float speed = (meta.speed > 0.0F) ? meta.speed : 1.0F;
    changed =
        inspector_drag_float(label, &degrees, speed, 0.0F, 0.0F, "%.1f");
  }
  if (changed) {
    radians = degrees * kDegToRad;
  }
  mark_modified(modified, changed);
}

/// Draws a Quat field as pitch/yaw/roll degrees (Transform.rotation).
/// Storage stays the quaternion; see euler_degrees_from_quat's round-trip
/// policy comment for the pole (gimbal) behavior this widget inherits.
void draw_euler_degrees_field(const char *label, math::Quat &value,
                              bool *modified) noexcept {
  math::Vec3 degrees = euler_degrees_from_quat(value);
  const bool changed =
      inspector_drag_float3(label, &degrees.x, 1.0F, 0.0F, 0.0F, "%.1f");
  if (changed) {
    value = quat_from_euler_degrees(degrees);
  }
  mark_modified(modified, changed);
}

/// Draws a Uint32 enum-backed field as a named combo from metadata
/// labels; a stored value past the label range keeps a numeric preview so
/// real data is shown rather than silently clamped to the first entry.
void draw_enum_combo_field(const char *label, std::uint32_t &value,
                           const FieldMetadata &meta,
                           bool *modified) noexcept {
  char numericScratch[16] = {};
  const char *preview = nullptr;
  if (value < meta.enumLabelCount) {
    preview = meta.enumLabels[value];
  } else {
    std::snprintf(numericScratch, sizeof(numericScratch), "%u", value);
    preview = numericScratch;
  }
  begin_property(label);
  if (begin_combo(kPropertyValueId, preview)) {
    for (std::size_t i = 0U; i < meta.enumLabelCount; ++i) {
      const bool selected = (value == i);
      if (ImGui::Selectable(meta.enumLabels[i], selected) && !selected) {
        value = static_cast<std::uint32_t>(i);
        mark_modified(modified, true);
      }
    }
    ImGui::EndCombo();
  }
  end_property();
}

/// Draws a Uint32 bitmask field as per-bit checkboxes labelled with the
/// project's layer names, under a node that summarises the mask.
void draw_layer_mask_field(const char *label, std::uint32_t &mask,
                           bool *modified) noexcept {
  ImGui::PushID(label);
  char summary[128] = {};
  layer_mask_summary(mask, summary, sizeof(summary));
  if (ImGui::TreeNode("##layers", "%s: %s", label, summary)) {
    for (std::uint32_t bit = 0U; bit < kInspectorLayerCount; ++bit) {
      if ((bit % 4U) != 0U) {
        ImGui::SameLine();
      }
      bool set = (mask & (1U << bit)) != 0U;
      ImGui::PushID(static_cast<int>(bit));
      ImGui::SetNextItemWidth(editor_px(90.0F));
      const bool changed = ImGui::Checkbox(inspector_layer_name(bit), &set);
      ImGui::PopID();
      if (changed) {
        if (set) {
          mask |= (1U << bit);
        } else {
          mask &= ~(1U << bit);
        }
        mark_modified(modified, true);
      }
    }
    ImGui::TreePop();
  }
  ImGui::PopID();
}

/// The scratch a field's label is built in.
struct FieldLabel final {
  char name[64] = {};
  char withSuffix[112] = {};
};

/// A field's label: its display name, then `suffix` (the multi
/// Inspector's " (mixed)"), built in `scratch`. No unit is named: a value
/// reads as the number it is, as the owner set (2026-12-11).
const char *field_label(const core::TypeField &field, const FieldMetadata *meta,
                        const char *suffix, FieldLabel *scratch) noexcept {
  return label_with_suffix(
      display_label(field, meta, scratch->name, sizeof(scratch->name)), suffix,
      scratch->withSuffix, sizeof(scratch->withSuffix));
}

/// A bool field as a checkbox on its property row.
void draw_bool_field(const char *label, bool *value, bool *modified) noexcept {
  if (value == nullptr) {
    return;
  }
  begin_property(label);
  mark_modified(modified, toggle_switch(kPropertyValueId, value));
  end_property();
}

/// False while `meta` ties its row to another field's value that
/// `instance` does not hold; true for a row shown whatever the state.
bool shown_for_state(const core::TypeDescriptor &desc, void *instance,
                     const FieldMetadata *meta) noexcept {
  if ((meta == nullptr) || (meta->shownWhenField == nullptr)) {
    return true;
  }
  const core::TypeField *other = desc.find_field(meta->shownWhenField);
  if (other == nullptr) {
    return true;
  }
  std::uint32_t value = meta->shownWhenValue;
  if (other->kind == core::TypeField::Kind::Uint32) {
    const std::uint32_t *held = desc.field_ptr<std::uint32_t>(instance, *other);
    value = (held != nullptr) ? *held : value;
  } else if (other->kind == core::TypeField::Kind::Int32) {
    const std::int32_t *held = desc.field_ptr<std::int32_t>(instance, *other);
    value = (held != nullptr) ? static_cast<std::uint32_t>(*held) : value;
  } else if (other->kind == core::TypeField::Kind::Bool) {
    const bool *held = desc.field_ptr<bool>(instance, *other);
    value = (held != nullptr) ? static_cast<std::uint32_t>(*held) : value;
  }
  return value == meta->shownWhenValue;
}

/// Whether `field` of `instance` has a row: not an advanced field while
/// advanced fields are hidden, and not one tied to a state `instance` is
/// not in.
bool field_shown(const core::TypeDescriptor &desc, void *instance,
                 const core::TypeField &field, bool showAdvanced) noexcept {
  const FieldMetadata *meta = find_field_metadata(desc.name, field.name);
  if ((meta != nullptr) && meta->advanced && !showAdvanced) {
    return false;
  }
  return shown_for_state(desc, instance, meta);
}

void draw_field(const core::TypeDescriptor &desc, void *instance,
                const core::TypeField &field, bool showAdvanced,
                bool *modified, const char *labelSuffix = nullptr) noexcept {
  if ((instance == nullptr) || (field.name == nullptr)) {
    return;
  }

  if (!field_shown(desc, instance, field, showAdvanced)) {
    return;
  }
  const FieldMetadata *meta = find_field_metadata(desc.name, field.name);
  const bool readOnly = (meta != nullptr) && meta->readOnly;
  if (readOnly) {
    ImGui::BeginDisabled();
  }

  FieldLabel scratch{};
  const char *label = field_label(field, meta, labelSuffix, &scratch);

  switch (field.kind) {
  case core::TypeField::Kind::Float: {
    float *value = desc.field_ptr<float>(instance, field);
    if (value == nullptr) {
      break;
    }
    if ((meta != nullptr) && (meta->widget == InspectorWidget::AngleDegrees)) {
      draw_angle_degrees_field(label, *value, *meta, modified);
    } else if ((meta != nullptr) &&
              ((meta->widget == InspectorWidget::Drag) ||
               (meta->widget == InspectorWidget::Slider))) {
      const float speed = (meta->speed > 0.0F) ? meta->speed : 0.1F;
      const bool ranged = meta->max > meta->min;
      bool changed = false;
      if ((meta->widget == InspectorWidget::Slider) && ranged) {
        changed = inspector_slider_float(label, value, meta->min, meta->max);
      } else {
        changed =
            inspector_drag_float(label, value, speed, meta->min, meta->max);
      }
      mark_modified(modified, changed);
    } else {
      mark_modified(modified, inspector_input_float(label, value));
    }
    break;
  }
  case core::TypeField::Kind::Int32: {
    std::int32_t *value = desc.field_ptr<std::int32_t>(instance, field);
    if (value != nullptr) {
      mark_modified(modified,
                    inspector_input_int(label, value));
    }
    break;
  }
  case core::TypeField::Kind::Uint32: {
    std::uint32_t *value = desc.field_ptr<std::uint32_t>(instance, field);
    if (value == nullptr) {
      break;
    }
    if ((meta != nullptr) && (meta->widget == InspectorWidget::LayerMask)) {
      draw_layer_mask_field(label, *value, modified);
    } else if ((meta != nullptr) && (meta->widget == InspectorWidget::Enum) &&
               (meta->enumLabels != nullptr) && (meta->enumLabelCount > 0U)) {
      draw_enum_combo_field(label, *value, *meta, modified);
    } else {
      mark_modified(modified,
                    inspector_input_uint(label, value));
    }
    break;
  }
  case core::TypeField::Kind::Bool: {
    draw_bool_field(label, desc.field_ptr<bool>(instance, field), modified);
    break;
  }
  case core::TypeField::Kind::Vec2: {
    math::Vec2 *value = desc.field_ptr<math::Vec2>(instance, field);
    if (value != nullptr) {
      draw_vec2_field(label, *value, modified);
    }
    break;
  }
  case core::TypeField::Kind::Vec3: {
    math::Vec3 *value = desc.field_ptr<math::Vec3>(instance, field);
    if (value == nullptr) {
      break;
    }
    if ((meta != nullptr) && (meta->widget == InspectorWidget::Color)) {
      mark_modified(modified, inspector_linear_color3(label, &value->x));
    } else if ((meta != nullptr) &&
              ((meta->widget == InspectorWidget::Drag) ||
               (meta->widget == InspectorWidget::Slider))) {
      draw_vec3_ranged_field(label, *value, *meta, modified);
    } else {
      draw_vec3_field(label, *value, modified);
    }
    break;
  }
  case core::TypeField::Kind::Vec4: {
    math::Vec4 *value = desc.field_ptr<math::Vec4>(instance, field);
    if (value != nullptr) {
      draw_vec4_field(label, *value, modified);
    }
    break;
  }
  case core::TypeField::Kind::Quat: {
    math::Quat *value = desc.field_ptr<math::Quat>(instance, field);
    if (value == nullptr) {
      break;
    }
    if ((meta != nullptr) && (meta->widget == InspectorWidget::EulerDegrees)) {
      draw_euler_degrees_field(label, *value, modified);
    } else {
      draw_quat_raw_field(label, *value, modified);
    }
    break;
  }
  }

  draw_tooltip(meta);
  if (readOnly) {
    ImGui::EndDisabled();
  }
}

} // namespace

bool draw_reflected_component_fields(const char *typeName, void *instance,
                                     bool showAdvanced) noexcept {
  if ((typeName == nullptr) || (instance == nullptr)) {
    return false;
  }

  const core::TypeDescriptor *desc =
      core::global_type_registry().find_type(typeName);
  if (desc == nullptr) {
    return false;
  }

  // The section header already names the component, so a heading earns
  // its place only where the shown fields fall into two or more named
  // categories; one named category, with or without uncategorised
  // fields beside it, is just the component again.
  bool severalCategories = false;
  const char *firstCategory = nullptr;
  for (std::size_t i = 0U; i < desc->fieldCount; ++i) {
    if (!field_shown(*desc, instance, desc->fields[i], showAdvanced)) {
      continue;
    }
    const char *category = field_category(*desc, desc->fields[i]);
    if (std::strcmp(category, "General") == 0) {
      continue;
    }
    if (firstCategory == nullptr) {
      firstCategory = category;
    } else if (std::strcmp(firstCategory, category) != 0) {
      severalCategories = true;
      break;
    }
  }
  bool modified = false;
  const char *lastCategory = nullptr;
  for (std::size_t i = 0U; i < desc->fieldCount; ++i) {
    const core::TypeField &field = desc->fields[i];
    if (!field_shown(*desc, instance, field, showAdvanced)) {
      continue;
    }
    const char *category = field_category(*desc, field);
    if ((lastCategory == nullptr) || (std::strcmp(lastCategory, category) != 0)) {
      if (severalCategories && (std::strcmp(category, "General") != 0)) {
        ImGui::SeparatorText(category);
      }
      lastCategory = category;
    }
    draw_field(*desc, instance, field, showAdvanced, &modified);
  }

  return modified;
}

bool draw_reflected_field(const char *typeName, const char *fieldName,
                         void *instance, const char *labelSuffix,
                         bool showAdvanced) noexcept {
  if ((typeName == nullptr) || (fieldName == nullptr) ||
      (instance == nullptr)) {
    return false;
  }

  const core::TypeDescriptor *desc =
      core::global_type_registry().find_type(typeName);
  if (desc == nullptr) {
    return false;
  }
  const core::TypeField *field = desc->find_field(fieldName);
  if (field == nullptr) {
    return false;
  }

  bool modified = false;
  draw_field(*desc, instance, *field, showAdvanced, &modified, labelSuffix);
  return modified;
}

} // namespace engine::editor
