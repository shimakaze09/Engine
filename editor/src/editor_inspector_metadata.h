// Declares the editor's semantic Inspector metadata: per-field display
// hints (name, category, tooltip, range, widget kind, the state a value
// has a use in) and per-component display metadata, plus the pure
// Euler<->quaternion and layer-name helpers the metadata-driven widgets
// use. Presentation only: nothing here changes reflected field
// offsets/kinds or persisted storage layout.

#pragma once

#include <cstdint>

#include "engine/math/quat.h"
#include "engine/math/vec3.h"

namespace engine::editor {

/// Enumerates how the Inspector's generic reflected-field loop should draw
/// one field, layered over the raw core::TypeField::Kind. `Auto` keeps the
/// existing per-Kind default (plain InputFloat/InputScalar/Checkbox/...).
enum class InspectorWidget : std::uint8_t {
  Auto,
  Slider,
  Drag,
  Color,
  AngleDegrees, // a single radian float, edited/displayed in degrees
  EulerDegrees, // a Quat field, edited/displayed as pitch/yaw/roll degrees
  LayerMask,    // a Uint32 field, edited as named bit checkboxes
  Enum,         // an integer-backed field edited via a named combo box
};

/// The values of a switch in FieldMetadata::appliesWhenValues.
inline constexpr std::uint32_t kWhenOff = 1U << 0U;
inline constexpr std::uint32_t kWhenOn = 1U << 1U;

/// Semantic metadata for one reflected field of one component type. Looked
/// up by (typeName, fieldName) against core::TypeDescriptor's own strings so
/// the table stays keyed to the same identity the reflected-field loop
/// already walks; a miss falls back to Auto/no-range defaults, so
/// omitting a row never hides a field, only leaves it looking raw.
struct FieldMetadata final {
  const char *typeName = nullptr;
  const char *fieldName = nullptr;
  const char *displayName = nullptr;
  const char *category = "General";
  const char *tooltip = nullptr;
  float speed = 0.0F; // 0 => widget's own default drag/slider speed
  float min = 0.0F;
  float max = 0.0F; // min == max == 0 => unranged
  InspectorWidget widget = InspectorWidget::Auto;
  bool advanced = false; // hidden unless the Inspector's Advanced view is on
  bool readOnly = false;
  // widget == Enum: display strings indexed by the field's integer value.
  const char *const *enumLabels = nullptr;
  std::size_t enumLabelCount = 0U;
  // A row whose field is not a reflected core::TypeField: it is drawn by a
  // custom widget ahead of the generic loop (which looks this table up by
  // the same (typeName, fieldName) key) because TypeField::Kind cannot
  // describe the field. Every other row must name a registered field, and
  // a custom-drawn row must not shadow one; engine_unit_editor_inspector_
  // metadata checks both against the runtime schema, so a row cannot
  // silently drift away from the member it annotates.
  bool customDrawer = false;
  // A row whose value has a use only while another field of the same
  // component holds one of some values: that field's name (an integer or
  // bool field, itself tied to none), nullptr for a value always in use,
  // and those values, bit n standing for n. While it has none, a row tied
  // to a mode is left out, as Unity shows a camera's Field of View only in
  // perspective and its Size only in orthographic; one tied to a switch
  // stays right under it, greyed, and says to turn the switch.
  const char *appliesWhenField = nullptr;
  std::uint32_t appliesWhenValues = 0U;
};

/// Looks up field metadata for (typeName, fieldName); nullptr on a miss (the
/// caller falls back to Auto-widget defaults, never to hiding the field).
const FieldMetadata *find_field_metadata(const char *typeName,
                                         const char *fieldName) noexcept;

/// Every field-metadata row in table order, for whole-table audits (the
/// schema-resolution test); the count is written to outCount.
const FieldMetadata *field_metadata_rows(std::size_t *outCount) noexcept;

/// Semantic metadata for one persistent component type: how the Inspector
/// labels its section header and groups it in the Add Component menu.
struct ComponentMetadata final {
  const char *typeName = nullptr;
  const char *displayName = nullptr;
  const char *category = "General";
  const char *tooltip = nullptr;
  /// Why the Add Component menu does not offer this component, or null
  /// when it does. A component is withheld only with its reason written
  /// here -- one no pass consumes yet changes nothing -- so none can be
  /// hidden by an unexplained flag and forgotten once it works. An entity
  /// that already carries a withheld component still shows it in the
  /// Inspector and can remove it.
  const char *notOfferedReason = nullptr;
};

/// Looks up component metadata by core::TypeDescriptor name
/// ("engine::runtime::Transform", ...); nullptr on a miss (the caller falls
/// back to the raw C++ type name so no component becomes unlabeled).
const ComponentMetadata *find_component_metadata(const char *typeName) noexcept;

/// Every component-metadata row in table order, for whole-table audits; the
/// count is written to outCount.
const ComponentMetadata *
component_metadata_rows(std::size_t *outCount) noexcept;

/// Converts a rotation to pitch/yaw/roll degrees for display, using the same
/// axis convention as math::to_euler (pitch about +X, yaw about +Y, roll
/// about +Z; q = qy(yaw) * qx(pitch) * qz(roll)). Round-trip policy:
/// storage stays the normalized quaternion; this is a presentation
/// projection recomputed fresh from the quaternion every call, not a staged
/// value, so a quat->degrees->quat round trip always reconstructs the
/// identical rotation (verified in editor_inspector_metadata_test.cpp),
/// including through the pitch = +-90 deg gimbal pole (math::to_euler
/// folds the pole's combined yaw+-roll value into yaw and reports
/// roll = 0). The one thing not preserved at that pole is the specific
/// (yaw, roll) split the user last typed; editing away from the pole is a
/// stable, exact round trip of the full triple.
math::Vec3 euler_degrees_from_quat(const math::Quat &rotation) noexcept;
/// Inverse of euler_degrees_from_quat; always returns a normalized
/// quaternion (from_euler composes three unit rotations).
math::Quat quat_from_euler_degrees(const math::Vec3 &degrees) noexcept;

/// Number of collision-layer bit slots the LayerMask widget offers: one
/// checkbox per bit, so the author never computes a bitmask by hand.
inline constexpr std::size_t kInspectorLayerCount = 32U;
/// Which layers a mask's bits are: physics collision layers or render
/// layers, each set named by the project.
enum class LayerNameSet : std::uint8_t { Collision, Render };
/// Returns the display label for bit `index` of `set`: the name the
/// project gives that layer (Project Settings > Physics or Rendering),
/// else "Layer N"; nullptr when index is out of range.
const char *
inspector_layer_name(std::uint32_t index,
                     LayerNameSet set = LayerNameSet::Collision) noexcept;
/// Writes a one-line summary of `mask` into `out`: "Nothing", "Everything",
/// or the set layers' labels in bit order, ending ", +N" for the N that do
/// not fit `capacity`.
void layer_mask_summary(std::uint32_t mask, char *out, std::size_t capacity,
                        LayerNameSet set = LayerNameSet::Collision) noexcept;

} // namespace engine::editor
