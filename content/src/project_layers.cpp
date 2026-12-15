// Implements the project document's layer sections, declared in
// project_document.h and project_document_json.h: the collision layers'
// names and matrix ("physics") and the render layers' names
// ("rendering"). Both name lists share one reader, one validation and one
// writer, since each is 32 optional, unique name tokens keyed by bit.

#include "project_document_json.h"

#include "engine/content/project_document.h"

#include <cstdint>
#include <cstdio>
#include <cstring>

#include "engine/core/string_util.h"

namespace engine::content {

namespace {

using project_json::Appender;
using project_json::check_members;
using project_json::read_string;
using project_json::refuse;

/// 32 layer names keyed by bit, as both layer sets hold them.
using LayerNames = char[32][kCollisionLayerNameCapacity];

static_assert(kMaxCollisionLayers == 32U && kMaxRenderLayers == 32U);

/// Reads a layer bit: an integer from 0 to 31.
std::expected<void, ProjectReadFailure>
read_layer_bit(const core::JsonParser &parser, const core::JsonValue &value,
               const char *field, std::uint32_t *out) noexcept {
  std::int64_t number = 0;
  if (!parser.as_int64(value, &number)) {
    return refuse(field, "is not an integer");
  }
  if ((number < 0) || (number >= 32)) {
    return refuse(field, "is not a layer from 0 to 31");
  }
  *out = static_cast<std::uint32_t>(number);
  return {};
}

/// Reads one {"bit", "name"} entry of `prefix` (a "<section>.layers[i]"
/// field) into `names`: the bit a whole layer, named once, the name
/// present and not empty.
std::expected<void, ProjectReadFailure>
read_layer_entry(const core::JsonParser &parser, const core::JsonValue &element,
                 const char *prefix, LayerNames &names) noexcept {
  constexpr const char *kLayerKeys[] = {"bit", "name"};
  if (element.type != core::JsonValue::Type::Object) {
    return refuse(prefix, "is not an object");
  }
  if (auto r = check_members(parser, element, kLayerKeys, 2U, prefix);
      !r.has_value()) {
    return r;
  }
  char bitField[64] = {};
  std::snprintf(bitField, sizeof(bitField), "%s.bit", prefix);
  core::JsonValue bitValue{};
  if (!parser.get_object_field(element, "bit", &bitValue)) {
    return refuse(bitField, "is missing");
  }
  std::uint32_t bit = 0U;
  if (auto r = read_layer_bit(parser, bitValue, bitField, &bit);
      !r.has_value()) {
    return r;
  }
  if (names[bit][0] != '\0') {
    return refuse(bitField, "names a layer an earlier entry named");
  }
  char nameField[64] = {};
  std::snprintf(nameField, sizeof(nameField), "%s.name", prefix);
  if (auto r = read_string(parser, element, "name", nameField, names[bit],
                           sizeof(names[bit]));
      !r.has_value()) {
    return r;
  }
  if (names[bit][0] == '\0') {
    return refuse(nameField, "is empty; leave the layer out instead");
  }
  return {};
}

/// Reads the "layers" array `layers` of `section` into `names`: not
/// empty, at most 32 entries, each read_layer_entry's.
std::expected<void, ProjectReadFailure>
read_layer_names(const core::JsonParser &parser, const core::JsonValue &layers,
                 const char *section, LayerNames &names) noexcept {
  char field[40] = {};
  std::snprintf(field, sizeof(field), "%s.layers", section);
  if (layers.type != core::JsonValue::Type::Array) {
    return refuse(field, "is not an array");
  }
  const std::size_t count = parser.array_size(layers);
  if (count == 0U) {
    return refuse(field, "is empty; omit it instead");
  }
  if (count > 32U) {
    return refuse(field, "names more than 32 layers");
  }
  for (std::size_t i = 0U; i < count; ++i) {
    std::snprintf(field, sizeof(field), "%s.layers[%zu]", section, i);
    core::JsonValue element{};
    if (!parser.get_array_element(layers, i, &element)) {
      return refuse(field, "is not an object");
    }
    if (auto r = read_layer_entry(parser, element, field, names);
        !r.has_value()) {
      return r;
    }
  }
  return {};
}

/// Reads the "ignoredPairs" array `pairs` into `out`'s matrix: not empty,
/// each a pair of layer bits, no pair twice.
std::expected<void, ProjectReadFailure>
read_ignored_pairs(const core::JsonParser &parser, const core::JsonValue &pairs,
                   ProjectCollisionLayers *out) noexcept {
  if (pairs.type != core::JsonValue::Type::Array) {
    return refuse("physics.ignoredPairs", "is not an array");
  }
  const std::size_t count = parser.array_size(pairs);
  if (count == 0U) {
    return refuse("physics.ignoredPairs", "is empty; omit it instead");
  }
  for (std::size_t i = 0U; i < count; ++i) {
    char field[48] = {};
    std::snprintf(field, sizeof(field), "physics.ignoredPairs[%zu]", i);
    core::JsonValue element{};
    if (!parser.get_array_element(pairs, i, &element) ||
        (element.type != core::JsonValue::Type::Array) ||
        (parser.array_size(element) != 2U)) {
      return refuse(field, "is not a pair of layers");
    }
    std::uint32_t bits[2] = {};
    for (std::size_t k = 0U; k < 2U; ++k) {
      core::JsonValue bitValue{};
      if (!parser.get_array_element(element, k, &bitValue)) {
        return refuse(field, "is not a pair of layers");
      }
      if (auto r = read_layer_bit(parser, bitValue, field, &bits[k]);
          !r.has_value()) {
        return r;
      }
    }
    if ((out->collides[bits[0]] & (1U << bits[1])) == 0U) {
      return refuse(field, "repeats an earlier pair");
    }
    set_collision_layer_pair(out, bits[0], bits[1], false);
  }
  return {};
}

/// Refuses a name in `names` that is not a name token or that repeats an
/// earlier one ignoring case, naming it as "<section>.layers[<bit>].name".
std::expected<void, ProjectReadFailure>
validate_layer_names(const LayerNames &names, const char *section) noexcept {
  for (std::uint32_t i = 0U; i < 32U; ++i) {
    char field[48] = {};
    std::snprintf(field, sizeof(field), "%s.layers[%u].name", section, i);
    const char *name = names[i];
    if (std::memchr(name, '\0', kCollisionLayerNameCapacity) == nullptr) {
      return refuse(field, "is too long");
    }
    if (name[0] == '\0') {
      continue;
    }
    if (!core::name_token_is_valid(name, kCollisionLayerNameCapacity - 1U)) {
      return refuse(field, "is not 1 to 31 bytes of letters (CJK, kana and "
                           "Hangul included), digits, '_', '-' and '.'");
    }
    for (std::uint32_t j = 0U; j < i; ++j) {
      if (core::equals_ignoring_case(name, names[j])) {
        return refuse(field, "repeats an earlier layer's name");
      }
    }
  }
  return {};
}

/// The bit `name` names in `names` ignoring case, or -1.
int find_layer(const LayerNames &names, const char *name) noexcept {
  if ((name == nullptr) || (name[0] == '\0')) {
    return -1;
  }
  for (std::size_t i = 0U; i < 32U; ++i) {
    if (core::equals_ignoring_case(names[i], name)) {
      return static_cast<int>(i);
    }
  }
  return -1;
}

/// Whether any of `names` is set.
bool any_name(const LayerNames &names) noexcept {
  for (const auto &name : names) {
    if (name[0] != '\0') {
      return true;
    }
  }
  return false;
}

/// Appends `"layers": [...]` for `names`, by bit, so the same names always
/// write the same bytes however they were read.
void format_layer_names(const LayerNames &names, Appender &a) noexcept {
  a.text("\n    \"layers\": [");
  bool first = true;
  for (std::uint32_t i = 0U; i < 32U; ++i) {
    if (names[i][0] == '\0') {
      continue;
    }
    char number[48] = {};
    std::snprintf(number, sizeof(number), "{\"bit\": %u, \"name\": ", i);
    a.text(first ? "\n      " : ",\n      ");
    a.text(number);
    a.quoted(names[i]);
    a.text("}");
    first = false;
  }
  a.text("\n    ]");
}

/// Appends `"ignoredPairs": [...]` for `layers`' matrix, as (low, high) in
/// ascending order.
void format_ignored_pairs(const ProjectCollisionLayers &layers,
                          Appender &a) noexcept {
  a.text("\n    \"ignoredPairs\": [");
  bool first = true;
  for (std::uint32_t i = 0U; i < kMaxCollisionLayers; ++i) {
    for (std::uint32_t j = i; j < kMaxCollisionLayers; ++j) {
      if ((layers.collides[i] & (1U << j)) != 0U) {
        continue;
      }
      char number[48] = {};
      std::snprintf(number, sizeof(number), "[%u, %u]", i, j);
      a.text(first ? "\n      " : ",\n      ");
      a.text(number);
      first = false;
    }
  }
  a.text("\n    ]");
}

} // namespace

bool collision_layers_are_default(
    const ProjectCollisionLayers &layers) noexcept {
  for (std::size_t i = 0U; i < kMaxCollisionLayers; ++i) {
    if (layers.collides[i] != 0xFFFFFFFFU) {
      return false;
    }
  }
  return !any_name(layers.names);
}

int find_collision_layer(const ProjectCollisionLayers &layers,
                         const char *name) noexcept {
  return find_layer(layers.names, name);
}

void set_collision_layer_pair(ProjectCollisionLayers *layers, std::uint32_t a,
                              std::uint32_t b, bool collide) noexcept {
  if ((layers == nullptr) || (a >= kMaxCollisionLayers) ||
      (b >= kMaxCollisionLayers)) {
    return;
  }
  if (collide) {
    layers->collides[a] |= (1U << b);
    layers->collides[b] |= (1U << a);
  } else {
    layers->collides[a] &= ~(1U << b);
    layers->collides[b] &= ~(1U << a);
  }
}

std::expected<void, ProjectReadFailure>
validate_collision_layers(const ProjectCollisionLayers &layers) noexcept {
  if (auto r = validate_layer_names(layers.names, "physics"); !r.has_value()) {
    return r;
  }
  for (std::uint32_t i = 0U; i < kMaxCollisionLayers; ++i) {
    for (std::uint32_t j = 0U; j < kMaxCollisionLayers; ++j) {
      const bool ij = (layers.collides[i] & (1U << j)) != 0U;
      const bool ji = (layers.collides[j] & (1U << i)) != 0U;
      if (ij != ji) {
        return refuse("physics.ignoredPairs",
                      "is not symmetric: a pair collides one way round only");
      }
    }
  }
  return {};
}

bool render_layers_are_default(const ProjectRenderLayers &layers) noexcept {
  return !any_name(layers.names);
}

int find_render_layer(const ProjectRenderLayers &layers,
                      const char *name) noexcept {
  return find_layer(layers.names, name);
}

std::expected<void, ProjectReadFailure>
validate_render_layers(const ProjectRenderLayers &layers) noexcept {
  return validate_layer_names(layers.names, "rendering");
}

namespace {

/// Reads the "physics" object into `out`.
std::expected<void, ProjectReadFailure>
read_physics(const core::JsonParser &parser, const core::JsonValue &physics,
             ProjectCollisionLayers *out) noexcept {
  if (physics.type != core::JsonValue::Type::Object) {
    return refuse("physics", "is not an object");
  }
  constexpr const char *kPhysicsKeys[] = {"layers", "ignoredPairs"};
  if (auto r = check_members(parser, physics, kPhysicsKeys, 2U, "physics");
      !r.has_value()) {
    return r;
  }
  if (parser.object_size(physics) == 0U) {
    // Absent is how a project keeps the default layers; an empty object
    // would be a second spelling of the same thing.
    return refuse("physics", "is empty; omit it instead");
  }
  core::JsonValue layers{};
  if (parser.get_object_field(physics, "layers", &layers)) {
    if (auto r = read_layer_names(parser, layers, "physics", out->names);
        !r.has_value()) {
      return r;
    }
  }
  core::JsonValue pairs{};
  if (parser.get_object_field(physics, "ignoredPairs", &pairs)) {
    return read_ignored_pairs(parser, pairs, out);
  }
  return {};
}

/// Reads the "rendering" object into `out`.
std::expected<void, ProjectReadFailure>
read_rendering(const core::JsonParser &parser, const core::JsonValue &rendering,
               ProjectRenderLayers *out) noexcept {
  if (rendering.type != core::JsonValue::Type::Object) {
    return refuse("rendering", "is not an object");
  }
  constexpr const char *kRenderingKeys[] = {"layers"};
  if (auto r =
          check_members(parser, rendering, kRenderingKeys, 1U, "rendering");
      !r.has_value()) {
    return r;
  }
  core::JsonValue layers{};
  if (!parser.get_object_field(rendering, "layers", &layers)) {
    // Absent is how a project keeps every layer unnamed.
    return refuse("rendering", "is empty; omit it instead");
  }
  return read_layer_names(parser, layers, "rendering", out->names);
}

} // namespace

namespace project_json {

std::expected<void, ProjectReadFailure>
read_project_layers(const core::JsonParser &parser, const core::JsonValue &root,
                    ProjectDocument *out) noexcept {
  core::JsonValue physics{};
  if (parser.get_object_field(root, "physics", &physics)) {
    if (auto r = read_physics(parser, physics, &out->collisionLayers);
        !r.has_value()) {
      return r;
    }
  }
  core::JsonValue rendering{};
  if (parser.get_object_field(root, "rendering", &rendering)) {
    return read_rendering(parser, rendering, &out->renderLayers);
  }
  return {};
}

std::expected<void, ProjectReadFailure>
validate_project_layers(const ProjectDocument &document) noexcept {
  if (auto r = validate_collision_layers(document.collisionLayers);
      !r.has_value()) {
    return r;
  }
  return validate_render_layers(document.renderLayers);
}

void format_project_layers(const ProjectDocument &document,
                           Appender &a) noexcept {
  const ProjectCollisionLayers &layers = document.collisionLayers;
  if (!collision_layers_are_default(layers)) {
    const bool anyName = any_name(layers.names);
    bool anyPair = false;
    for (std::uint32_t i = 0U; i < kMaxCollisionLayers; ++i) {
      anyPair = anyPair || (layers.collides[i] != 0xFFFFFFFFU);
    }
    a.text(",\n  \"physics\": {");
    if (anyName) {
      format_layer_names(layers.names, a);
    }
    if (anyPair) {
      a.text(anyName ? "," : "");
      format_ignored_pairs(layers, a);
    }
    a.text("\n  }");
  }
  if (!render_layers_are_default(document.renderLayers)) {
    a.text(",\n  \"rendering\": {");
    format_layer_names(document.renderLayers.names, a);
    a.text("\n  }");
  }
}

} // namespace project_json

} // namespace engine::content
