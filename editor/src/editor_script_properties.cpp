// Implements the Script section's property fields: a small cache of
// script scans keyed by path and file time, the typed field for each
// declared property, and the staging of each change as an undoable edit
// of the entity's override set.

#include "editor_script_properties.h"

#include "editor_commands.h"
#include "editor_component_registry.h"
#include "editor_entity_symbol.h"
#include "editor_facet_combos.h"
#include "editor_facet_controls.h"
#include "editor_facet_menus.h"
#include "editor_facet_properties.h"
#include "editor_inspector_widgets.h"
#include "editor_number_field.h"
#include "editor_reference_pickers.h"
#include "editor_session.h"
#include "editor_theme.h"
#include "engine/content/asset_identity.h"
#include "engine/runtime/editor_asset_service.h"

#include "imgui.h"

#include <cinttypes>
#include <cstddef>
#include <cstdio>
#include <cstring>

#include "engine/core/vfs.h"

namespace engine::editor {

namespace {

using runtime::ScriptPropertiesComponent;
using runtime::ScriptPropertyType;
using runtime::ScriptPropertyValue;
using scripting::ScriptPropertyDecl;
using scripting::ScriptPropertySchema;

/// Scripts whose scans are kept at once; the Inspector shows one entity's
/// script at a time, so a few cover switching between selections.
constexpr std::size_t kSchemaCacheSize = 8U;
/// Largest script the editor scans; a larger file is not one a person
/// edits by hand.
constexpr std::uint64_t kMaxScannedScriptBytes = 4U * 1024U * 1024U;

struct SchemaCacheEntry final {
  char path[runtime::ScriptComponent::kMaxPathLength + 1U] = {};
  std::int64_t mtime = 0;
  bool readable = false;
  bool used = false;
  std::uint64_t lastUse = 0U;
  ScriptPropertySchema schema{};
};

SchemaCacheEntry g_schemas[kSchemaCacheSize] = {};
std::uint64_t g_useClock = 0U;


/// Reads and scans the script into `entry`.
void scan_into(SchemaCacheEntry &entry, const char *path,
               std::int64_t mtime) noexcept {
  entry.mtime = mtime;
  entry.readable = false;
  entry.schema = ScriptPropertySchema{};
  void *data = nullptr;
  std::size_t size = 0U;
  if (!core::vfs_read_binary_bounded(path, kMaxScannedScriptBytes, &data,
                                     &size)) {
    return;
  }
  scripting::scan_script_properties(static_cast<const char *>(data), size,
                                    &entry.schema);
  core::vfs_free(data);
  entry.readable = true;
}

/// Writes the entity `id` names, as format_script_value says.
void format_entity(runtime::PersistentId id, char *out,
                   std::size_t capacity) noexcept {
  const runtime::World *world = editor_session().world;
  const runtime::Entity entity = (world != nullptr)
                                     ? world->find_entity_by_persistent_id(id)
                                     : runtime::kInvalidEntity;
  if ((world == nullptr) || !world->is_alive(entity)) {
    std::snprintf(out, capacity, "entity %u", static_cast<unsigned>(id));
    return;
  }
  char label[kEntityLabelSize] = {};
  entity_display_label(*world, entity, label, sizeof(label));
  // Display only: a name longer than the text's room is cut.
  std::snprintf(out, capacity, "%.80s", label);
}

} // namespace

void format_script_value(const ScriptPropertyValue &value, char *out,
                         std::size_t capacity) noexcept {
  switch (value.type) {
  case ScriptPropertyType::Bool:
    std::snprintf(out, capacity, "%s", value.boolValue ? "true" : "false");
    return;
  case ScriptPropertyType::Integer:
    std::snprintf(out, capacity, "%" PRId64, value.integerValue);
    return;
  case ScriptPropertyType::Float:
    std::snprintf(out, capacity, "%g", static_cast<double>(value.floatValue));
    return;
  case ScriptPropertyType::String:
    std::snprintf(out, capacity, "\"%s\"", value.text);
    return;
  case ScriptPropertyType::Vec3:
    std::snprintf(out, capacity, "(%g, %g, %g)",
                  static_cast<double>(value.vector[0]),
                  static_cast<double>(value.vector[1]),
                  static_cast<double>(value.vector[2]));
    return;
  case ScriptPropertyType::Color:
    std::snprintf(out, capacity, "rgba(%g, %g, %g, %g)",
                  static_cast<double>(value.vector[0]),
                  static_cast<double>(value.vector[1]),
                  static_cast<double>(value.vector[2]),
                  static_cast<double>(value.vector[3]));
    return;
  case ScriptPropertyType::Entity:
    format_entity(value.entity, out, capacity);
    return;
  case ScriptPropertyType::Asset:
    if (!content::format_asset_ref(value.asset, out, capacity)) {
      std::snprintf(out, capacity, "%s", "none");
    }
    return;
  }
  std::snprintf(out, capacity, "?");
}

namespace {

/// Stages `after` as the entity's override set, one undoable edit.
void stage_overrides(runtime::Entity entity,
                     const ScriptPropertiesComponent &before,
                     const ScriptPropertiesComponent &after) noexcept {
  ComponentEditSnapshot from{};
  from.scriptProperties = before;
  ComponentEditSnapshot to{};
  to.scriptProperties = after;
  static_cast<void>(inspector_stage_component_edit(
      entity, ComponentEditType::ScriptProperties, from, to));
}

/// An integer property's drag field, kept inside its declared range.
bool draw_integer_value(const ScriptPropertyDecl &decl,
                        ScriptPropertyValue *value) noexcept {
  const std::int64_t minValue =
      decl.hasMin ? static_cast<std::int64_t>(decl.minValue) : 0;
  const std::int64_t maxValue =
      decl.hasMax ? static_cast<std::int64_t>(decl.maxValue) : 0;
  const bool ranged = decl.hasMin && decl.hasMax;
  std::int64_t edited = value->integerValue;
  const NumberDrag drag{0.25F, ranged ? &minValue : nullptr,
                        ranged ? &maxValue : nullptr};
  if (!number_field(kPropertyValueId, ImGuiDataType_S64, &edited, drag)) {
    return false;
  }
  if (decl.hasMin && (edited < minValue)) {
    edited = minValue;
  }
  if (decl.hasMax && (edited > maxValue)) {
    edited = maxValue;
  }
  value->integerValue = edited;
  return true;
}

/// A float property's drag field, kept inside its declared range.
bool draw_float_value(const ScriptPropertyDecl &decl,
                      ScriptPropertyValue *value) noexcept {
  const float minValue = decl.hasMin ? static_cast<float>(decl.minValue) : 0.0F;
  const float maxValue = decl.hasMax ? static_cast<float>(decl.maxValue) : 0.0F;
  const bool ranged = decl.hasMin && decl.hasMax;
  float edited = value->floatValue;
  if (!inspector_drag_float(kPropertyValueId, &edited, 0.01F,
                            ranged ? minValue : 0.0F,
                            ranged ? maxValue : 0.0F)) {
    return false;
  }
  if (decl.hasMin && (edited < minValue)) {
    edited = minValue;
  }
  if (decl.hasMax && (edited > maxValue)) {
    edited = maxValue;
  }
  value->floatValue = edited;
  return true;
}

/// Draws the typed value widget for one declared property in the current
/// property row; true, with `*value` updated, when the author changed it.
bool draw_value(const ScriptPropertyDecl &decl,
                ScriptPropertyValue *value) noexcept {
  switch (decl.defaultValue.type) {
  case ScriptPropertyType::Integer:
    return draw_integer_value(decl, value);
  case ScriptPropertyType::Float:
    return draw_float_value(decl, value);
  case ScriptPropertyType::String: {
    // ImGui keeps the text being typed while the field is active; the
    // value is taken once, when the edit ends.
    char text[ScriptPropertyValue::kMaxTextLength + 1U] = {};
    std::memcpy(text, value->text, sizeof(text));
    ImGui::InputText(kPropertyValueId, text, sizeof(text));
    if (!ImGui::IsItemDeactivatedAfterEdit() ||
        (std::strcmp(text, value->text) == 0)) {
      return false;
    }
    std::memcpy(value->text, text, sizeof(value->text));
    return true;
  }
  case ScriptPropertyType::Bool:
  case ScriptPropertyType::Vec3:
  case ScriptPropertyType::Color:
  case ScriptPropertyType::Entity:
  case ScriptPropertyType::Asset:
    // draw_field gives these a row of their own.
    return false;
  }
  return false;
}

/// Draws an enum's value as a menu of its values, each read as a label
/// reads ("run_fast" as "Run Fast"); choosing one stores its string. A
/// stored value the script no longer lists shows an empty field.
bool draw_enum_value(const ScriptPropertyDecl &decl,
                     ScriptPropertyValue *value) noexcept {
  char shown[ScriptPropertyDecl::kMaxOptions]
            [ScriptPropertyValue::kMaxTextLength + 1U] = {};
  const char *names[ScriptPropertyDecl::kMaxOptions] = {};
  const int count = static_cast<int>(decl.optionCount);
  for (int i = 0; i < count; ++i) {
    nice_label(
        scripting::script_property_option(decl, static_cast<std::size_t>(i)),
        shown[i], sizeof(shown[i]));
    names[i] = shown[i];
  }
  int index = static_cast<int>(
      scripting::find_script_property_option(decl, value->text));
  if (!combo(kPropertyValueId, &index, names, count)) {
    return false;
  }
  std::snprintf(
      value->text, sizeof(value->text), "%s",
      scripting::script_property_option(decl, static_cast<std::size_t>(index)));
  return true;
}

/// True when `entity` carries the component type `context` points at.
bool entity_has_component(const runtime::World &, runtime::Entity entity,
                          const void *context) noexcept {
  return has_component_of_type(*static_cast<const ComponentEditType *>(context),
                               entity);
}

/// A component property: the entity picker, offering only the entities
/// that carry the component it names, as a Unity field of type Rigidbody
/// offers only objects with one.
bool draw_component_field(const char *label, const ScriptPropertyDecl &decl,
                          ScriptPropertyValue *value) noexcept {
  ComponentEditType type{};
  if (!find_component_edit_type(decl.component, &type)) {
    begin_property(label);
    ImGui::TextDisabled("No component is named \"%s\"", decl.component);
    end_property();
    return false;
  }
  return draw_entity_reference_picker(
      label, &value->entity, EntityPickerFilter{&entity_has_component, &type});
}

/// Draws one declared property as a row: `label`, then its typed field. A
/// vec3 or color opens the row itself, with its channels' width, so its
/// label moves above it in a panel too narrow for both, as the
/// Transform's vectors do.
bool draw_field(const char *label, const ScriptPropertyDecl &decl,
                ScriptPropertyValue *value) noexcept {
  if (decl.optionCount > 0U) {
    begin_property(label);
    const bool changed = draw_enum_value(decl, value);
    end_property();
    return changed;
  }
  if (decl.defaultValue.type == ScriptPropertyType::Vec3) {
    return inspector_drag_float3(
        label, value->vector, 0.01F,
        decl.hasMin ? static_cast<float>(decl.minValue) : 0.0F,
        decl.hasMax ? static_cast<float>(decl.maxValue) : 0.0F);
  }
  if (decl.component[0] != '\0') {
    return draw_component_field(label, decl, value);
  }
  if (decl.defaultValue.type == ScriptPropertyType::Entity) {
    // A searchable list of the scene's named entities, with a broken
    // reference shown and cleared, as the Mesh's Capture Source is.
    return draw_entity_reference_picker(label, &value->entity);
  }
  if (decl.defaultValue.type == ScriptPropertyType::Asset) {
    // Saved by identity, as the Mesh component's mesh is, so a rename or
    // a move costs it nothing; the picker works by this session's id.
    std::uint64_t id = runtime::editor_asset_id(value->asset);
    const core::AssetRef before = value->asset;
    if (!draw_asset_reference_picker(label, decl.assetKind, &id,
                                     &value->asset)) {
      return false;
    }
    if (id == 0U) {
      value->asset = core::AssetRef{};
    }
    return !(value->asset == before);
  }
  if (decl.defaultValue.type == ScriptPropertyType::Color) {
    // Stored linear, as every colour the engine takes is, so a tint a
    // script hands to a light or material shows the swatch it renders;
    // shown as 8-bit codes, as those colours are, so four channels fit.
    return inspector_linear_color4(label, value->vector);
  }
  if (decl.defaultValue.type == ScriptPropertyType::Bool) {
    return switch_row(label, &value->boolValue);
  }
  begin_property(label);
  const bool changed = draw_value(decl, value);
  end_property();
  return changed;
}

/// Lists the values the entity keeps for properties its script does not
/// declare (renamed, removed, or a script that does not read), each with a
/// button that removes it; they are never dropped silently.
void draw_kept_values(runtime::Entity entity, std::size_t behaviour,
                      const ScriptPropertiesComponent &overrides,
                      const ScriptPropertySchema *schema) noexcept {
  bool header = false;
  for (std::size_t i = 0U; i < overrides.count; ++i) {
    const ScriptPropertiesComponent::Override &entry = overrides.overrides[i];
    if ((entry.behaviour != behaviour) ||
        ((schema != nullptr) &&
         (scripting::find_script_property(*schema, entry.name) != nullptr))) {
      continue;
    }
    if (!header) {
      quiet_note("Values kept for properties its script does not declare:",
                 ThemeTone::Warning);
      header = true;
    }
    char text[kScriptValueTextSize] = {};
    format_script_value(entry.value, text, sizeof(text));
    if (kept_row(entry.name, text,
                 "Remove this entity's value. It is kept until then, so a "
                 "renamed or removed property loses nothing.")) {
      ScriptPropertiesComponent edited = overrides;
      static_cast<void>(
          runtime::script_properties_clear(&edited, behaviour, entry.name));
      stage_overrides(entity, overrides, edited);
      inspector_commit_pending_edit();
      return;
    }
  }
}

} // namespace

const ScriptPropertySchema *
script_property_schema(const char *scriptPath) noexcept {
  if ((scriptPath == nullptr) || (scriptPath[0] == '\0')) {
    return nullptr;
  }
  const std::int64_t mtime = core::vfs_file_mtime(scriptPath);
  ++g_useClock;
  SchemaCacheEntry *slot = nullptr;
  for (SchemaCacheEntry &entry : g_schemas) {
    if (entry.used && (std::strcmp(entry.path, scriptPath) == 0)) {
      slot = &entry;
      break;
    }
  }
  if (slot == nullptr) {
    // The least recently used entry makes room.
    slot = &g_schemas[0];
    for (SchemaCacheEntry &entry : g_schemas) {
      if (!entry.used) {
        slot = &entry;
        break;
      }
      if (entry.lastUse < slot->lastUse) {
        slot = &entry;
      }
    }
    slot->used = true;
    std::snprintf(slot->path, sizeof(slot->path), "%s", scriptPath);
    scan_into(*slot, scriptPath, mtime);
  } else if (slot->mtime != mtime) {
    scan_into(*slot, scriptPath, mtime);
  }
  slot->lastUse = g_useClock;
  return slot->readable ? &slot->schema : nullptr;
}

bool script_properties_with_value(const ScriptPropertiesComponent &current,
                                  std::size_t behaviour, const char *name,
                                  const ScriptPropertyValue &value,
                                  const ScriptPropertyValue &defaultValue,
                                  ScriptPropertiesComponent *out) noexcept {
  ScriptPropertiesComponent edited = current;
  if (math::script_property_values_equal(value, defaultValue)) {
    static_cast<void>(
        runtime::script_properties_clear(&edited, behaviour, name));
  } else if (!runtime::script_properties_set(&edited, behaviour, name,
                                             value)) {
    return false;
  }
  *out = edited;
  return true;
}

namespace {

/// What resting on a property's row says: what the script says of it, then
/// its name there, its type and its default, and whether this entity's
/// value differs, with how to reset it while the scene can be edited.
void explain_property(const ScriptPropertyDecl &decl,
                      bool overridden) noexcept {
  char shown[kScriptValueTextSize] = {};
  format_script_value(decl.defaultValue, shown, sizeof(shown));
  char about[sizeof(decl.name) + kScriptValueTextSize + 32U] = {};
  std::snprintf(about, sizeof(about), "%s (%s, default %s)", decl.name,
                scripting::script_property_type_name(decl.defaultValue.type),
                shown);
  explain_row(decl.tooltip, about);
  if (overridden) {
    explain_row(world_is_editable()
                    ? "This entity's value differs; right-click to reset it."
                    : "This entity's value differs.");
  }
}

/// One property's row: the entity's value, in the accent's ink where it
/// differs from the script's default, which a right-click resets it to, and
/// under it what is wrong with a stored value of another type. An edit or a
/// reset is staged as an edit of the entity's overrides.
void draw_declared_property(
    runtime::Entity entity, std::size_t behaviour,
    const ScriptPropertyDecl &decl,
    const ScriptPropertiesComponent &overrides) noexcept {
  const ScriptPropertiesComponent::Override *entry =
      runtime::script_property_override(overrides, behaviour, decl.name);
  const bool stale =
      (entry != nullptr) && (entry->value.type != decl.defaultValue.type);
  const bool overridden = (entry != nullptr) && !stale;
  ScriptPropertyValue value = overridden ? entry->value : decl.defaultValue;
  char label[64] = {};
  nice_label(decl.name, label, sizeof(label));
  if (overridden) {
    ImGui::PushStyleColor(ImGuiCol_Text, theme_tone_color(ThemeTone::Info));
  }
  const bool changed = draw_field(label, decl, &value);
  if (overridden) {
    ImGui::PopStyleColor();
  }
  explain_property(decl, overridden);
  bool reset = false;
  if (begin_row_menu("PropertyMenu")) {
    reset = menu_item(Symbol::Undo, "Reset to Default", nullptr, false,
                      entry != nullptr);
    ImGui::EndPopup();
  }
  if (stale) {
    ImGui::TextColored(
        theme_tone_color(ThemeTone::Danger),
        "The stored value is a %s; the script now declares a %s.",
        scripting::script_property_type_name(entry->value.type),
        scripting::script_property_type_name(decl.defaultValue.type));
    reset = value_button("Reset") || reset;
  }
  ScriptPropertiesComponent edited{};
  if (reset) {
    edited = overrides;
    static_cast<void>(
        runtime::script_properties_clear(&edited, behaviour, decl.name));
    stage_overrides(entity, overrides, edited);
    inspector_commit_pending_edit();
  } else if (changed &&
             script_properties_with_value(overrides, behaviour, decl.name,
                                          value, decl.defaultValue, &edited)) {
    stage_overrides(entity, overrides, edited);
  }
}

/// What the script's declarations got wrong, a line each.
void draw_schema_problems(const ScriptPropertySchema &schema,
                          const char *scriptPath) noexcept {
  for (std::size_t i = 0U; i < schema.diagnosticCount; ++i) {
    ImGui::TextColored(theme_tone_color(ThemeTone::Danger), "%s line %u: %s",
                       scriptPath,
                       static_cast<unsigned>(schema.diagnostics[i].line),
                       schema.diagnostics[i].message);
  }
  if (schema.droppedDiagnostics > 0U) {
    ImGui::TextColored(theme_tone_color(ThemeTone::Danger),
                       "%zu more problems in %s", schema.droppedDiagnostics,
                       scriptPath);
  }
}

} // namespace

void draw_script_property_fields(runtime::Entity entity, std::size_t behaviour,
                                 const char *scriptPath) noexcept {
  runtime::World *world = editor_session().world;
  if ((world == nullptr) || (scriptPath == nullptr) ||
      (scriptPath[0] == '\0')) {
    return;
  }
  const ScriptPropertySchema *schema = script_property_schema(scriptPath);
  ScriptPropertiesComponent overrides{};
  if (world->get_script_properties_ptr(entity) != nullptr) {
    static_cast<void>(world->get_script_properties(entity, &overrides));
  }

  ImGui::PushID("ScriptProperties");
  if (schema == nullptr) {
    ImGui::TextColored(theme_tone_color(ThemeTone::Danger),
                       "Script not found or unreadable: %s", scriptPath);
  } else {
    for (std::size_t i = 0U; i < schema->count; ++i) {
      ImGui::PushID(schema->properties[i].name);
      draw_declared_property(entity, behaviour, schema->properties[i],
                             overrides);
      ImGui::PopID();
    }
    draw_schema_problems(*schema, scriptPath);
  }
  draw_kept_values(entity, behaviour, overrides, schema);
  ImGui::PopID();
}

void reset_script_property_schemas() noexcept {
  for (SchemaCacheEntry &entry : g_schemas) {
    entry = SchemaCacheEntry{};
  }
  g_useClock = 0U;
}

} // namespace engine::editor
