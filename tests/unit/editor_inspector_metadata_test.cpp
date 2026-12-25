// Verifies the Inspector's semantic metadata tables and the pure Euler-
// degrees<->quaternion round-trip helpers (issue #156): field/component
// metadata lookups hit for annotated rows and miss safely for unknown
// ones, every metadata row resolves against the runtime reflection schema
// (#177 item 4), says what its value is for and gives no least without a
// most, which ImGui takes for no range at all (#1703), and the Euler round
// trip is exact away from the pitch = +-90 deg gimbal pole and stays a valid
// (renormalized) rotation at the pole. Collision layer labels follow the
// project's names, falling back to "Layer N", and a mask summary names its
// layers in bit order, says "Nothing" and "Everything", and counts what does
// not fit.

#include "editor_inspector_metadata.h"
#include "editor_inspector_metadata_test_hooks.h"

#include "engine/content/project_document.h"
#include "engine/core/reflect.h"
#include "engine/math/quat.h"
#include "engine/runtime/collision_layers.h"
#include "engine/runtime/reflect_types.h"

#include <cmath>
#include <cstdio>
#include <cstring>
#include <span>

namespace {

namespace math = engine::math;

using engine::editor::ComponentMetadata;
using engine::editor::FieldMetadata;
using engine::editor::InspectorWidget;


bool nearly_equal(float a, float b, float tolerance) noexcept {
  return std::fabs(a - b) <= tolerance;
}

/// A known annotated field (Transform.rotation) resolves to the expected
/// widget kind; an unannotated/unknown lookup misses cleanly.
int check_field_metadata_lookup() noexcept {
  const FieldMetadata *rotation = engine::editor::find_field_metadata(
      "engine::runtime::Transform", "rotation");
  if (rotation == nullptr) {
    return 1;
  }
  if (rotation->widget != InspectorWidget::EulerDegrees) {
    return 2;
  }
  const FieldMetadata *layer = engine::editor::find_field_metadata(
      "engine::runtime::Collider", "collisionLayer");
  if ((layer == nullptr) || (layer->widget != InspectorWidget::LayerMask)) {
    return 4;
  }

  const FieldMetadata *shape = engine::editor::find_field_metadata(
      "engine::runtime::Collider", "shape");
  if ((shape == nullptr) || (shape->widget != InspectorWidget::Enum) ||
      (shape->enumLabels == nullptr) || (shape->enumLabelCount != 3U) ||
      (std::strcmp(shape->enumLabels[0], "Box") != 0) ||
      (std::strcmp(shape->enumLabels[1], "Sphere") != 0) ||
      (std::strcmp(shape->enumLabels[2], "Capsule") != 0)) {
    return 8;
  }

  const FieldMetadata *lightType = engine::editor::find_field_metadata(
      "engine::runtime::LightComponent", "type");
  if ((lightType == nullptr) || (lightType->widget != InspectorWidget::Enum) ||
      (lightType->enumLabelCount != 2U)) {
    return 9;
  }

  if (engine::editor::find_field_metadata(nullptr, "rotation") != nullptr) {
    return 5;
  }
  if (engine::editor::find_field_metadata("engine::runtime::Transform",
                                          "doesNotExist") != nullptr) {
    return 6;
  }
  if (engine::editor::find_field_metadata("engine::runtime::NotAType",
                                          "position") != nullptr) {
    return 7;
  }
  return 0;
}

/// Every persistent component type has a display name distinct from a
/// missing-lookup nullptr, and an unknown type name misses cleanly.
int check_component_metadata_lookup() noexcept {
  const ComponentMetadata *transform = engine::editor::find_component_metadata(
      "engine::runtime::Transform");
  if ((transform == nullptr) || (transform->displayName == nullptr)) {
    return 1;
  }
  if (std::strcmp(transform->displayName, "Transform") != 0) {
    return 2;
  }

  const ComponentMetadata *mesh = engine::editor::find_component_metadata(
      "engine::runtime::MeshComponent");
  if ((mesh == nullptr) || (std::strcmp(mesh->category, "Rendering") != 0)) {
    return 3;
  }

  if (engine::editor::find_component_metadata("engine::runtime::NotAType") !=
      nullptr) {
    return 4;
  }
  if (engine::editor::find_component_metadata(nullptr) != nullptr) {
    return 5;
  }
  return 0;
}

/// Round trip through degrees is exact (within float tolerance) for angle
/// triples away from the pitch = +-90 deg gimbal pole -- the documented
/// exact case in euler_degrees_from_quat's declaration comment.
int check_euler_round_trip_away_from_pole() noexcept {
  const float kCases[][3] = {
      {0.0F, 0.0F, 0.0F},
      {30.0F, 45.0F, 60.0F},
      {-20.0F, 70.0F, -135.0F},
      {10.0F, -10.0F, 10.0F},
      {89.0F, 15.0F, -15.0F},
      {-89.0F, -15.0F, 15.0F},
  };
  for (const auto &c : kCases) {
    const math::Vec3 degreesIn(c[0], c[1], c[2]);
    const math::Quat q = engine::editor::quat_from_euler_degrees(degreesIn);
    const math::Vec3 degreesOut = engine::editor::euler_degrees_from_quat(q);
    const math::Quat roundTrip =
        engine::editor::quat_from_euler_degrees(degreesOut);

    // Compare the reconstructed quaternion, not the raw angles, since a
    // sign-flipped quaternion (q and -q) represents the identical rotation;
    // |dot| ~= 1 is the correct equivalence test.
    const float dot = (q.x * roundTrip.x) + (q.y * roundTrip.y) +
                      (q.z * roundTrip.z) + (q.w * roundTrip.w);
    if (!nearly_equal(std::fabs(dot), 1.0F, 1.0e-4F)) {
      return 1;
    }
  }
  return 0;
}

/// At the pitch = +-90 deg gimbal pole, the round trip still reproduces the
/// same rotation (documented as the one case where the recovered
/// yaw/roll split may differ from the original input split).
int check_euler_round_trip_at_pole_preserves_rotation() noexcept {
  const math::Vec3 degreesIn(90.0F, 40.0F, 20.0F);
  const math::Quat q = engine::editor::quat_from_euler_degrees(degreesIn);
  const math::Vec3 degreesOut = engine::editor::euler_degrees_from_quat(q);
  const math::Quat roundTrip =
      engine::editor::quat_from_euler_degrees(degreesOut);

  const float dot = (q.x * roundTrip.x) + (q.y * roundTrip.y) +
                    (q.z * roundTrip.z) + (q.w * roundTrip.w);
  if (!nearly_equal(std::fabs(dot), 1.0F, 1.0e-4F)) {
    return 1;
  }

  // The result stays a unit quaternion (no drift/denormalization through
  // the degrees round trip).
  const float lengthSq = (roundTrip.x * roundTrip.x) +
                        (roundTrip.y * roundTrip.y) +
                        (roundTrip.z * roundTrip.z) +
                        (roundTrip.w * roundTrip.w);
  if (!nearly_equal(lengthSq, 1.0F, 1.0e-4F)) {
    return 2;
  }
  return 0;
}

/// Identity quaternion maps to zero degrees on every axis.
int check_euler_identity() noexcept {
  const math::Vec3 degrees =
      engine::editor::euler_degrees_from_quat(math::Quat());
  if (!nearly_equal(degrees.x, 0.0F, 1.0e-5F) ||
      !nearly_equal(degrees.y, 0.0F, 1.0e-5F) ||
      !nearly_equal(degrees.z, 0.0F, 1.0e-5F)) {
    return 1;
  }
  return 0;
}

/// A pure 90 deg yaw-only rotation round-trips exactly through the widget
/// helpers (a common authoring case: turning an object to face a
/// direction).
int check_euler_yaw_only() noexcept {
  const math::Vec3 degreesIn(0.0F, 90.0F, 0.0F);
  const math::Quat q = engine::editor::quat_from_euler_degrees(degreesIn);
  const math::Vec3 degreesOut = engine::editor::euler_degrees_from_quat(q);
  if (!nearly_equal(degreesOut.x, 0.0F, 0.1F) ||
      !nearly_equal(degreesOut.y, 90.0F, 0.1F) ||
      !nearly_equal(degreesOut.z, 0.0F, 0.1F)) {
    return 1;
  }
  return 0;
}

/// EXPECTATION (#177 item 4): every metadata row resolves against the
/// runtime reflection schema by proof rather than by review. A field row
/// names a registered type and, unless it declares a custom drawer, a
/// registered field of that type; a custom-drawer row must not shadow a
/// reflected field (the flag would then be stale); no (type, field) key
/// appears twice (first-match lookup would hide the second); a row shown
/// only for another field's value names an integer or bool field of its
/// own type (a typo would show it always); and every component row names
/// a registered type.
int check_metadata_rows_resolve_to_schema() noexcept {
  engine::runtime::ensure_runtime_reflection_registered();
  const engine::core::TypeRegistry &registry =
      engine::core::global_type_registry();

  const std::span<const FieldMetadata> fieldRows =
      engine::editor::field_metadata_rows();
  if (fieldRows.empty()) {
    return 1;
  }
  std::size_t customDrawn = 0U;
  for (std::size_t i = 0U; i < fieldRows.size(); ++i) {
    const FieldMetadata &row = fieldRows[i];
    if ((row.typeName == nullptr) || (row.fieldName == nullptr)) {
      std::fprintf(stderr, "row %zu has a null key\n", i);
      return 2;
    }
    const engine::core::TypeDescriptor *type =
        registry.find_type(row.typeName);
    if (type == nullptr) {
      std::fprintf(stderr, "row %s.%s names an unregistered type\n",
                   row.typeName, row.fieldName);
      return 3;
    }
    const engine::core::TypeField *field = type->find_field(row.fieldName);
    if (row.customDrawer) {
      ++customDrawn;
      if (field != nullptr) {
        std::fprintf(stderr, "custom-drawer row %s.%s shadows a reflected "
                             "field\n",
                     row.typeName, row.fieldName);
        return 4;
      }
    } else if (field == nullptr) {
      std::fprintf(stderr, "row %s.%s names no reflected field\n",
                   row.typeName, row.fieldName);
      return 5;
    }
    for (std::size_t j = 0U; j < i; ++j) {
      if ((std::strcmp(fieldRows[j].typeName, row.typeName) == 0) &&
          (std::strcmp(fieldRows[j].fieldName, row.fieldName) == 0)) {
        std::fprintf(stderr, "row %s.%s is duplicated\n", row.typeName,
                     row.fieldName);
        return 6;
      }
    }
    if (row.appliesWhenField != nullptr) {
      const engine::core::TypeField *gate =
          type->find_field(row.appliesWhenField);
      using Kind = engine::core::TypeField::Kind;
      if ((gate == nullptr) ||
          ((gate->kind != Kind::Uint32) && (gate->kind != Kind::Int32) &&
           (gate->kind != Kind::Bool))) {
        std::fprintf(stderr,
                     "row %s.%s is tied to %s, no integer or bool "
                     "field of its type\n",
                     row.typeName, row.fieldName, row.appliesWhenField);
        return 10;
      }
      if (row.appliesWhenValues == 0U) {
        std::fprintf(stderr, "row %s.%s has a use at no value of %s\n",
                     row.typeName, row.fieldName, row.appliesWhenField);
        return 11;
      }
      const engine::editor::FieldMetadata *gateRow =
          engine::editor::find_field_metadata(row.typeName,
                                              row.appliesWhenField);
      if ((gateRow != nullptr) && (gateRow->appliesWhenField != nullptr)) {
        std::fprintf(stderr, "row %s.%s is tied to %s, itself tied to %s\n",
                     row.typeName, row.fieldName, row.appliesWhenField,
                     gateRow->appliesWhenField);
        return 12;
      }
    }
  }
  // The custom-drawn set is exactly the two enum fields TypeField::Kind
  // cannot describe (Collider.shape, LightComponent.type).
  if (customDrawn != 2U) {
    return 7;
  }

  const std::span<const ComponentMetadata> componentRows =
      engine::editor::component_metadata_rows();
  if (componentRows.empty()) {
    return 8;
  }
  for (std::size_t i = 0U; i < componentRows.size(); ++i) {
    if ((componentRows[i].typeName == nullptr) ||
        (registry.find_type(componentRows[i].typeName) == nullptr)) {
      std::fprintf(stderr, "component row %zu names an unregistered type\n",
                   i);
      return 9;
    }
  }
  return 0;
}

/// Every row says what its value is for, in a sentence that is more than its
/// label said again: the label alone cannot tell a newcomer.
int check_every_row_has_help() noexcept {
  const std::span<const FieldMetadata> rows =
      engine::editor::field_metadata_rows();
  int result = 0;
  for (const FieldMetadata &row : rows) {
    const char *help = (row.tooltip != nullptr) ? row.tooltip : "";
    const std::size_t length = std::strlen(help);
    const std::size_t label =
        (row.displayName != nullptr) ? std::strlen(row.displayName) : 0U;
    if ((length <= (label + 1U)) || (help[length - 1U] != '.')) {
      std::fprintf(stderr, "row %s.%s has no sentence of help: \"%s\"\n",
                   row.typeName, row.fieldName, help);
      result = 1;
    }
  }
  return rows.empty() ? 2 : result;
}

/// A row's range is either open at both ends or runs from its least up to a
/// greater most: a least alone holds nothing.
int check_every_range_holds() noexcept {
  int result = 0;
  for (const FieldMetadata &row : engine::editor::field_metadata_rows()) {
    const bool open = (row.min == 0.0F) && (row.max == 0.0F);
    if (!open && !(row.max > row.min)) {
      std::fprintf(stderr, "row %s.%s runs from %g to %g\n", row.typeName,
                   row.fieldName, static_cast<double>(row.min),
                   static_cast<double>(row.max));
      result = 1;
    }
  }
  return result;
}

/// Layer names cover the full advertised slot count and reject out-of-
/// range indices instead of reading past the table.
int check_layer_names_bounded() noexcept {
  for (std::uint32_t i = 0U; i < engine::editor::kInspectorLayerCount; ++i) {
    if (engine::editor::inspector_layer_name(i) == nullptr) {
      return 1;
    }
  }
  if (engine::editor::inspector_layer_name(
          static_cast<std::uint32_t>(engine::editor::kInspectorLayerCount)) !=
      nullptr) {
    return 2;
  }
  return 0;
}

/// Labels come from the project's layers, and unnamed bits keep theirs.
int check_layer_names_follow_project() noexcept {
  engine::content::ProjectCollisionLayers layers{};
  std::snprintf(layers.names[3], sizeof(layers.names[3]), "%s", "Player");
  engine::runtime::set_project_collision_layers(layers);
  const bool named =
      std::strcmp(engine::editor::inspector_layer_name(3U), "Player") == 0;
  const bool unnamed =
      std::strcmp(engine::editor::inspector_layer_name(4U), "Layer 4") == 0;
  engine::runtime::set_project_collision_layers(
      engine::content::ProjectCollisionLayers{});
  const bool restored =
      std::strcmp(engine::editor::inspector_layer_name(3U), "Layer 3") == 0;
  if (!named) {
    return 1;
  }
  if (!unnamed) {
    return 2;
  }
  return restored ? 0 : 3;
}

/// The summary a LayerMask node shows.
int check_layer_mask_summary() noexcept {
  engine::content::ProjectCollisionLayers layers{};
  std::snprintf(layers.names[1], sizeof(layers.names[1]), "%s", "Player");
  std::snprintf(layers.names[4], sizeof(layers.names[4]), "%s", "Enemy");
  engine::runtime::set_project_collision_layers(layers);
  char text[64] = {};
  int result = 0;
  engine::editor::layer_mask_summary(0U, text, sizeof(text));
  if (std::strcmp(text, "Nothing") != 0) {
    result = 1;
  }
  engine::editor::layer_mask_summary(0xFFFFFFFFU, text, sizeof(text));
  if ((result == 0) && (std::strcmp(text, "Everything") != 0)) {
    result = 2;
  }
  engine::editor::layer_mask_summary((1U << 4U) | (1U << 1U), text,
                                     sizeof(text));
  if ((result == 0) && (std::strcmp(text, "Player, Enemy") != 0)) {
    result = 3;
  }
  engine::editor::layer_mask_summary((1U << 1U) | (1U << 7U), text,
                                     sizeof(text));
  if ((result == 0) && (std::strcmp(text, "Player, Layer 7") != 0)) {
    result = 4;
  }
  // Every layer but one: 31 labels never fit 24 bytes, so the ones that do
  // are followed by the count of the rest.
  char small[24] = {};
  engine::editor::layer_mask_summary(~1U, small, sizeof(small));
  if ((result == 0) && (std::strcmp(small, "Player, Layer 2, +29") != 0)) {
    std::fprintf(stderr, "  summary: \"%s\"\n", small);
    result = 5;
  }
  engine::runtime::set_project_collision_layers(
      engine::content::ProjectCollisionLayers{});
  return result;
}

} // namespace

int main() {
  struct Case {
    const char *name;
    int (*fn)() noexcept;
  };
  const Case cases[] = {
      {"field_metadata_lookup", check_field_metadata_lookup},
      {"component_metadata_lookup", check_component_metadata_lookup},
      {"euler_round_trip_away_from_pole",
       check_euler_round_trip_away_from_pole},
      {"euler_round_trip_at_pole_preserves_rotation",
       check_euler_round_trip_at_pole_preserves_rotation},
      {"euler_identity", check_euler_identity},
      {"euler_yaw_only", check_euler_yaw_only},
      {"every_range_holds", check_every_range_holds},
      {"layer_names_bounded", check_layer_names_bounded},
      {"layer_names_follow_project", check_layer_names_follow_project},
      {"layer_mask_summary", check_layer_mask_summary},
      {"metadata_rows_resolve_to_schema",
       check_metadata_rows_resolve_to_schema},
      {"every_row_has_help", check_every_row_has_help},
  };
  for (const Case &c : cases) {
    const int result = c.fn();
    if (result != 0) {
      std::fprintf(stderr, "editor_inspector_metadata_test: %s failed: %d\n",
                   c.name, result);
      return result;
    }
  }
  std::printf("editor_inspector_metadata_test: all tests passed\n");
  return 0;
}
