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

#include "editor_facet_combos.h"
#include "editor_facet_controls.h"
#include "editor_facet_menus.h"
#include "editor_facet_properties.h"
#include "editor_inspector_metadata.h"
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

/// The category of a field that names none, which starts no heading.
constexpr const char *kNoCategory = "General";

/// One reflected field's row: the label it stands under, how its metadata
/// draws it, and the flag an edit sets.
struct FieldRow final {
  const char *label = nullptr;
  const FieldMetadata *meta = nullptr;
  bool *modified = nullptr;
};

void mark_modified(bool *modified, bool changed) noexcept {
  if ((modified != nullptr) && changed) {
    *modified = true;
  }
}

/// The widget `row`'s metadata asks for, or the kind's own.
InspectorWidget widget_of(const FieldRow &row) noexcept {
  return (row.meta != nullptr) ? row.meta->widget : InspectorWidget::Auto;
}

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

/// The category a field is listed under: its metadata's, or none.
const char *field_category(const core::TypeDescriptor &desc,
                           const core::TypeField &field) noexcept {
  const FieldMetadata *meta = find_field_metadata(desc.name, field.name);
  return ((meta != nullptr) && (meta->category != nullptr)) ? meta->category
                                                            : kNoCategory;
}

/// A vector as `count` lettered drags of the metadata's speed and range.
void draw_vector_field(const FieldRow &row, float *values, int count) noexcept {
  const InspectorWidget widget = widget_of(row);
  const bool ranged =
      (widget == InspectorWidget::Drag) || (widget == InspectorWidget::Slider);
  mark_modified(
      row.modified,
      inspector_drag_floats(
          row.label, values, count, ComponentLetters::Xyzw,
          ranged ? DragRange{row.meta->speed, row.meta->min, row.meta->max}
                 : DragRange{}));
}

void draw_vec2_field(const FieldRow &row, math::Vec2 &value) noexcept {
  draw_vector_field(row, &value.x, 2);
}

void draw_vec3_field(const FieldRow &row, math::Vec3 &value) noexcept {
  if (widget_of(row) == InspectorWidget::Color) {
    mark_modified(row.modified, inspector_linear_color3(row.label, &value.x));
    return;
  }
  draw_vector_field(row, &value.x, 3);
}

void draw_vec4_field(const FieldRow &row, math::Vec4 &value) noexcept {
  draw_vector_field(row, &value.x, 4);
}

/// Draws one radian-valued float field in degrees (SpotLight cone angles,
/// SceneCapture field of view); converts on both read and write.
void draw_angle_degrees_field(const FieldRow &row, float &radians) noexcept {
  const FieldMetadata &meta = *row.meta;
  float degrees = radians * kRadToDeg;
  bool changed = false;
  if (meta.max > meta.min) {
    changed =
        inspector_slider_float(row.label, &degrees, meta.min, meta.max, "%.1f");
  } else {
    const float speed = (meta.speed > 0.0F) ? meta.speed : 1.0F;
    changed =
        inspector_drag_float(row.label, &degrees, speed, 0.0F, 0.0F, "%.1f");
  }
  if (changed) {
    radians = degrees * kDegToRad;
  }
  mark_modified(row.modified, changed);
}

/// A Float as its metadata says: an angle in degrees, a slider over a
/// range, or a drag.
void draw_float_field(const FieldRow &row, float &value) noexcept {
  const InspectorWidget widget = widget_of(row);
  bool changed = false;
  if (widget == InspectorWidget::AngleDegrees) {
    draw_angle_degrees_field(row, value);
    return;
  }
  if ((widget == InspectorWidget::Slider) && (row.meta->max > row.meta->min)) {
    changed =
        inspector_slider_float(row.label, &value, row.meta->min, row.meta->max);
  } else if ((widget == InspectorWidget::Slider) ||
             (widget == InspectorWidget::Drag)) {
    changed = inspector_drag_float(row.label, &value, row.meta->speed,
                                   row.meta->min, row.meta->max);
  } else {
    changed = inspector_drag_float(row.label, &value);
  }
  mark_modified(row.modified, changed);
}

/// Draws a Quat field as pitch/yaw/roll degrees (Transform.rotation).
/// Storage stays the quaternion; see euler_degrees_from_quat's round-trip
/// policy comment for the pole (gimbal) behavior this widget inherits.
void draw_euler_degrees_field(const FieldRow &row, math::Quat &value) noexcept {
  math::Vec3 degrees = euler_degrees_from_quat(value);
  const bool changed =
      inspector_drag_float3(row.label, &degrees.x, 1.0F, 0.0F, 0.0F, "%.1f");
  if (changed) {
    value = quat_from_euler_degrees(degrees);
  }
  mark_modified(row.modified, changed);
}

void draw_quat_field(const FieldRow &row, math::Quat &value) noexcept {
  if (widget_of(row) == InspectorWidget::EulerDegrees) {
    draw_euler_degrees_field(row, value);
    return;
  }
  draw_vector_field(row, &value.x, 4);
}

/// Draws a Uint32 enum-backed field as a named combo from metadata
/// labels; a stored value past the label range keeps a numeric preview so
/// real data is shown rather than silently clamped to the first entry.
void draw_enum_combo_field(const FieldRow &row, std::uint32_t &value) noexcept {
  const FieldMetadata &meta = *row.meta;
  char numericScratch[16] = {};
  const char *preview = nullptr;
  if (value < meta.enumLabelCount) {
    preview = meta.enumLabels[value];
  } else {
    std::snprintf(numericScratch, sizeof(numericScratch), "%u", value);
    preview = numericScratch;
  }
  begin_property(row.label);
  cap_value_width(kChoiceWidth);
  if (begin_combo(kPropertyValueId, preview)) {
    for (std::size_t i = 0U; i < meta.enumLabelCount; ++i) {
      const bool selected = (value == i);
      if (choice_item(meta.enumLabels[i], selected) && !selected) {
        value = static_cast<std::uint32_t>(i);
        mark_modified(row.modified, true);
      }
    }
    ImGui::EndCombo();
  }
  end_property();
}

/// A Uint32 as its metadata says: a layer mask, a named choice, or a
/// number.
void draw_uint_field(const FieldRow &row, std::uint32_t &value) noexcept {
  const InspectorWidget widget = widget_of(row);
  if (widget == InspectorWidget::LayerMask) {
    draw_layer_mask_field(row.label, value, row.modified);
  } else if ((widget == InspectorWidget::Enum) &&
             (row.meta->enumLabels != nullptr) &&
             (row.meta->enumLabelCount > 0U)) {
    draw_enum_combo_field(row, value);
  } else {
    mark_modified(row.modified, inspector_drag_uint(row.label, &value));
  }
}

void draw_int_field(const FieldRow &row, std::int32_t &value) noexcept {
  mark_modified(row.modified, inspector_drag_int(row.label, &value));
}

void draw_bool_field(const FieldRow &row, bool &value) noexcept {
  mark_modified(row.modified, switch_row(row.label, &value));
}

/// Reads the mode or the switch `field` of `instance` holds, a switch as 0
/// or 1. False for a field that is neither, or that it does not hold.
bool read_state(const core::TypeDescriptor &desc, void *instance,
                const core::TypeField &field, std::uint32_t *out) noexcept {
  using Kind = core::TypeField::Kind;
  if (field.kind == Kind::Uint32) {
    const auto *held = desc.field_ptr<std::uint32_t>(instance, field);
    *out = (held != nullptr) ? *held : 0U;
    return held != nullptr;
  }
  if (field.kind == Kind::Int32) {
    const auto *held = desc.field_ptr<std::int32_t>(instance, field);
    *out = (held != nullptr) ? static_cast<std::uint32_t>(*held) : 0U;
    return held != nullptr;
  }
  if (field.kind == Kind::Bool) {
    const auto *held = desc.field_ptr<bool>(instance, field);
    *out = ((held != nullptr) && *held) ? 1U : 0U;
    return held != nullptr;
  }
  return false;
}

/// The field `field`'s row is tied to, or null for a row of its own.
const core::TypeField *tied_to(const core::TypeDescriptor &desc,
                               const core::TypeField &field) noexcept {
  const FieldMetadata *meta = find_field_metadata(desc.name, field.name);
  return ((meta != nullptr) && (meta->appliesWhenField != nullptr))
             ? desc.find_field(meta->appliesWhenField)
             : nullptr;
}

/// Whether `field`'s value has a use while `instance` holds what it does:
/// always, unless it is tied to a field that now holds another value.
bool field_applies(const core::TypeDescriptor &desc, void *instance,
                   const core::TypeField &field) noexcept {
  const core::TypeField *other = tied_to(desc, field);
  std::uint32_t held = 0U;
  if ((other == nullptr) || !read_state(desc, instance, *other, &held)) {
    return true;
  }
  const FieldMetadata *meta = find_field_metadata(desc.name, field.name);
  return (held < 32U) && ((meta->appliesWhenValues & (1U << held)) != 0U);
}

/// Whether `field` is tied to a switch, under which its row stands.
bool under_switch(const core::TypeDescriptor &desc,
                  const core::TypeField &field) noexcept {
  const core::TypeField *other = tied_to(desc, field);
  return (other != nullptr) && (other->kind == core::TypeField::Kind::Bool);
}

/// Whether `field` of `instance` has a row: not an advanced field while
/// advanced fields are hidden, and not one of a mode `instance` is not in.
/// What a switch turns off keeps its row, greyed.
bool field_shown(const core::TypeDescriptor &desc, void *instance,
                 const core::TypeField &field, bool showAdvanced) noexcept {
  if (field.name == nullptr) {
    return false;
  }
  const FieldMetadata *meta = find_field_metadata(desc.name, field.name);
  if ((meta != nullptr) && meta->advanced && !showAdvanced) {
    return false;
  }
  return under_switch(desc, field) || field_applies(desc, instance, field);
}

/// Writes how to give the value of a row its switch turns off a use: "To
/// use it, turn on Height Fog."
void switch_reason(const core::TypeDescriptor &desc,
                   const core::TypeField &field, char *out,
                   std::size_t capacity) noexcept {
  const core::TypeField *other = tied_to(desc, field);
  const FieldMetadata *meta = find_field_metadata(desc.name, field.name);
  char scratch[64] = {};
  std::snprintf(out, capacity, "To use it, turn %s %s.",
                ((meta->appliesWhenValues & kWhenOn) != 0U) ? "on" : "off",
                display_label(*other,
                              find_field_metadata(desc.name, other->name),
                              scratch, sizeof(scratch)));
}

/// Hands `draw` the value `field` names in `instance`; nothing for an
/// instance that does not hold it.
template <typename T>
void draw_held(const core::TypeDescriptor &desc, void *instance,
               const core::TypeField &field, const FieldRow &row,
               void (*draw)(const FieldRow &, T &) noexcept) noexcept {
  T *value = desc.field_ptr<T>(instance, field);
  if (value != nullptr) {
    draw(row, *value);
  }
}

/// The widget of `field`'s kind, over the value `instance` holds.
void draw_field_value(const core::TypeDescriptor &desc, void *instance,
                      const core::TypeField &field,
                      const FieldRow &row) noexcept {
  using Kind = core::TypeField::Kind;
  switch (field.kind) {
  case Kind::Float:
    draw_held<float>(desc, instance, field, row, &draw_float_field);
    break;
  case Kind::Int32:
    draw_held<std::int32_t>(desc, instance, field, row, &draw_int_field);
    break;
  case Kind::Uint32:
    draw_held<std::uint32_t>(desc, instance, field, row, &draw_uint_field);
    break;
  case Kind::Bool:
    draw_held<bool>(desc, instance, field, row, &draw_bool_field);
    break;
  case Kind::Vec2:
    draw_held<math::Vec2>(desc, instance, field, row, &draw_vec2_field);
    break;
  case Kind::Vec3:
    draw_held<math::Vec3>(desc, instance, field, row, &draw_vec3_field);
    break;
  case Kind::Vec4:
    draw_held<math::Vec4>(desc, instance, field, row, &draw_vec4_field);
    break;
  case Kind::Quat:
    draw_held<math::Quat>(desc, instance, field, row, &draw_quat_field);
    break;
  }
}

/// One field's row, `suffix` (the multi Inspector's " (mixed)") after its
/// display name. No unit is named: a value reads as the number it is, as
/// the owner set (2026-12-11). A row its switch turns off is greyed, and
/// says so with what the field is for.
void draw_field(const core::TypeDescriptor &desc, void *instance,
                const core::TypeField &field, bool *modified,
                const char *suffix = nullptr) noexcept {
  const FieldMetadata *meta = find_field_metadata(desc.name, field.name);
  char name[64] = {};
  char label[112] = {};
  // The ids start past "###": the first change of a drag ends the values'
  // being mixed, and the row has to stay the one dragged.
  std::snprintf(label, sizeof(label), "%s%s###row",
                display_label(field, meta, name, sizeof(name)),
                (suffix != nullptr) ? suffix : "");
  char why[96] = {};
  if (!field_applies(desc, instance, field)) {
    switch_reason(desc, field, why, sizeof(why));
  }
  // Two fields of a component may read alike, as the Fog's two densities
  // do under their headings: each has ids of its own.
  ImGui::PushID(field.name);
  ImGui::BeginDisabled((why[0] != '\0') ||
                       ((meta != nullptr) && meta->readOnly));
  draw_field_value(desc, instance, field, FieldRow{label, meta, modified});
  ImGui::EndDisabled();
  ImGui::PopID();
  explain_row((meta != nullptr) ? meta->tooltip : nullptr, why);
}

/// Puts the rows of a category together where its first one stands, so that
/// no category is headed twice; a field of none stays with the one before
/// it.
void gather_categories(const core::TypeDescriptor &desc,
                       FieldRows *rows) noexcept {
  std::array<const char *, core::TypeDescriptor::kMaxFields> category{};
  const char *last = kNoCategory;
  for (std::size_t i = 0U; i < rows->count; ++i) {
    const char *own = field_category(desc, *rows->fields[i]);
    last = (std::strcmp(own, kNoCategory) == 0) ? last : own;
    category[i] = last;
  }
  const auto fields = rows->fields;
  std::size_t count = 0U;
  for (std::size_t first = 0U; first < rows->count; ++first) {
    const char *const together = category[first];
    for (std::size_t i = first; (together != nullptr) && (i < rows->count);
         ++i) {
      if ((category[i] != nullptr) &&
          (std::strcmp(category[i], together) == 0)) {
        rows->fields[count++] = fields[i];
        category[i] = nullptr; // placed
      }
    }
  }
}

/// Adds `field` to `rows`, and after a switch the fields it turns on or
/// off, so they stand right under it.
void add_row(const core::TypeDescriptor &desc, void *instance,
             const core::TypeField &field, bool showAdvanced,
             FieldRows *rows) noexcept {
  rows->fields[rows->count++] = &field;
  for (std::size_t i = 0U; i < desc.fieldCount; ++i) {
    const core::TypeField &other = desc.fields[i];
    if (under_switch(desc, other) && (tied_to(desc, other) == &field) &&
        field_shown(desc, instance, other, showAdvanced)) {
      rows->fields[rows->count++] = &other;
    }
  }
}

/// A layer mask's menu: every layer and none at one click, then each layer
/// by its name in `set`, several chosen while the menu stays open. True
/// when `*mask` changed.
bool draw_layer_rows(std::uint32_t *mask, LayerNameSet set) noexcept {
  const std::uint32_t before = *mask;
  bool all = before == 0xFFFFFFFFU;
  if (check_item("Everything", &all)) {
    *mask = 0xFFFFFFFFU;
  }
  bool none = before == 0U;
  if (check_item("Nothing", &none)) {
    *mask = 0U;
  }
  ImGui::Separator();
  for (std::uint32_t bit = 0U; bit < kInspectorLayerCount; ++bit) {
    bool on = (before & (1U << bit)) != 0U;
    // Two layers may carry one name.
    ImGui::PushID(static_cast<int>(bit));
    if (check_item(inspector_layer_name(bit, set), &on)) {
      *mask ^= 1U << bit;
    }
    ImGui::PopID();
  }
  return *mask != before;
}

} // namespace

void draw_layer_mask_field(const char *label, std::uint32_t &mask,
                           bool *modified, LayerNameSet set) noexcept {
  char summary[128] = {};
  layer_mask_summary(mask, summary, sizeof(summary), set);
  begin_property(label);
  cap_value_width(kChoiceWidth);
  if (begin_combo(kPropertyValueId, summary, ImGuiComboFlags_HeightLarge)) {
    mark_modified(modified, draw_layer_rows(&mask, set));
    ImGui::EndCombo();
  }
  end_property();
}

FieldRows field_rows(const core::TypeDescriptor &desc, void *instance,
                     bool showAdvanced) noexcept {
  FieldRows rows{};
  for (std::size_t i = 0U; i < desc.fieldCount; ++i) {
    const core::TypeField &field = desc.fields[i];
    if (under_switch(desc, field) &&
        field_shown(desc, instance, *tied_to(desc, field), showAdvanced)) {
      continue; // its switch brings it
    }
    if (field_shown(desc, instance, field, showAdvanced)) {
      add_row(desc, instance, field, showAdvanced, &rows);
    }
  }
  gather_categories(desc, &rows);
  const char *first = nullptr;
  for (std::size_t i = 0U; i < rows.count; ++i) {
    const char *category = field_category(desc, *rows.fields[i]);
    if (std::strcmp(category, kNoCategory) == 0) {
      continue;
    }
    first = (first == nullptr) ? category : first;
    rows.headed = rows.headed || (std::strcmp(first, category) != 0);
  }
  return rows;
}

void head_field_row(const core::TypeDescriptor &desc, const FieldRows &rows,
                    std::size_t index, const char **category) noexcept {
  const char *own = field_category(desc, *rows.fields[index]);
  // A field of no category stays under the heading above it, so the
  // category it stands in the middle of is not headed twice.
  if ((std::strcmp(own, kNoCategory) == 0) ||
      ((*category != nullptr) && (std::strcmp(*category, own) == 0))) {
    return;
  }
  if (rows.headed) {
    group_heading(own);
  }
  *category = own;
}

bool draw_reflected_component_fields(const char *typeName, void *instance,
                                     bool showAdvanced,
                                     const char *openCategory) noexcept {
  if ((typeName == nullptr) || (instance == nullptr)) {
    return false;
  }
  const core::TypeDescriptor *desc =
      core::global_type_registry().find_type(typeName);
  if (desc == nullptr) {
    return false;
  }
  const FieldRows rows = field_rows(*desc, instance, showAdvanced);
  bool modified = false;
  const char *category = openCategory;
  for (std::size_t i = 0U; i < rows.count; ++i) {
    head_field_row(*desc, rows, i, &category);
    draw_field(*desc, instance, *rows.fields[i], &modified);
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
  if ((field == nullptr) ||
      !field_shown(*desc, instance, *field, showAdvanced)) {
    return false;
  }

  bool modified = false;
  draw_field(*desc, instance, *field, &modified, labelSuffix);
  return modified;
}

} // namespace engine::editor
