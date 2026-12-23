// Implements the Script section's behaviour list, laid out as Unity lays
// out an object's MonoBehaviours, and the command that edits the list and
// its property overrides as one undo step.

#include "editor_script_behaviours.h"

#include <cstdint>
#include <cstdio>
#include <cstring>

#include "editor_facet_controls.h"
#include "editor_facet_menus.h"
#include "editor_facet_properties.h"
#include "editor_reference_pickers.h"
#include "editor_script_properties.h"
#include "editor_session.h"
#include "editor_symbols.h"
#include "editor_theme.h"
#include "engine/core/logging.h"
#include "imgui.h"

namespace engine::editor {

namespace {

using runtime::ScriptComponent;
using runtime::ScriptPropertiesComponent;


// The path being chosen for a new behaviour; cleared once it is added.
char g_addPath[runtime::ScriptBehaviour::kMaxPathLength + 1U] = {};

/// The entity's current overrides, or an empty set.
ScriptPropertiesComponent current_properties(runtime::Entity entity) noexcept {
  ScriptPropertiesComponent properties{};
  runtime::World *world = editor_session().world;
  if ((world != nullptr) &&
      (world->get_script_properties_ptr(entity) != nullptr)) {
    static_cast<void>(world->get_script_properties(entity, &properties));
  }
  return properties;
}

/// Lists overrides that name a behaviour index past the list, which a file
/// or an older list left behind; they are kept until removed, like the
/// values a script stopped declaring.
void draw_orphaned_values(runtime::Entity entity, const ScriptComponent &script,
                          const ScriptPropertiesComponent &properties) noexcept {
  const std::size_t count = runtime::script_behaviour_count(script);
  bool any = false;
  for (std::size_t i = 0U; i < properties.count; ++i) {
    any = any || (properties.overrides[i].behaviour >= count);
  }
  if (!any) {
    return;
  }
  quiet_note("Values kept for behaviours this entity no longer has:",
             ThemeTone::Warning);
  for (std::size_t i = 0U; i < properties.count; ++i) {
    const ScriptPropertiesComponent::Override &entry = properties.overrides[i];
    if (entry.behaviour < count) {
      continue;
    }
    ImGui::PushID(static_cast<int>(i));
    char value[kScriptValueTextSize] = {};
    format_script_value(entry.value, value, sizeof(value));
    char kept[kScriptValueTextSize + 32U] = {};
    std::snprintf(kept, sizeof(kept), "%s (Behaviour %u)", value,
                  static_cast<unsigned>(entry.behaviour) + 1U);
    if (kept_row(entry.name, kept, "Remove this value")) {
      ScriptPropertiesComponent edited = properties;
      runtime::script_properties_erase(&edited, i);
      static_cast<void>(execute_script_behaviours_edit(entity, script, edited));
      ImGui::PopID();
      return;
    }
    ImGui::PopID();
  }
}

/// What a behaviour's menu asked for.
enum class BehaviourAction : std::uint8_t {
  None,
  MoveUp,
  MoveDown,
  Remove,
};

/// The row heading behaviour `b` of `count` when the entity runs more than
/// one, as Unity heads each MonoBehaviour: its script's symbol and name,
/// and at its end the menu that moves it or removes it.
BehaviourAction draw_behaviour_heading(const runtime::ScriptBehaviour &behaviour,
                                       std::size_t b,
                                       std::size_t count) noexcept {
  char stem[runtime::ScriptBehaviour::kMaxPathLength + 1U] = {};
  std::snprintf(stem, sizeof(stem), "%s", path_leaf(behaviour.scriptPath));
  char *dot = std::strrchr(stem, '.');
  if (dot != nullptr) {
    *dot = '\0';
  }
  char name[96] = {};
  nice_label(stem, name, sizeof(name));
  const float glyph = ImGui::GetFontSize();
  char label[160] = {};
  std::snprintf(label, sizeof(label), "%*s%s###behaviour_heading",
                label_pad_spaces(glyph + editor_px(6.0F)), "", name);
  begin_property(label);
  const ImVec2 at = ImGui::GetItemRectMin();
  draw_symbol(ImGui::GetWindowDrawList(), Symbol::Script,
              ImVec2(at.x, at.y + ((ImGui::GetFrameHeight() - glyph) * 0.5F)),
              glyph, theme_color_u32(current_theme_tokens().script));
  ImGui::SetCursorPosX(ImGui::GetCursorPosX() +
                       ImGui::GetContentRegionAvail().x -
                       ImGui::GetFrameHeight());
  SymbolButton more{};
  more.id = "##behaviour_menu";
  more.symbol = Symbol::More;
  more.tooltip = "Move or remove this behaviour";
  if (symbol_button(more)) {
    ImGui::OpenPopup("##behaviour_actions");
  }
  BehaviourAction action = BehaviourAction::None;
  if (ImGui::BeginPopup("##behaviour_actions")) {
    if (menu_item("Move Up", nullptr, false, b > 0U)) {
      action = BehaviourAction::MoveUp;
    }
    if (menu_item("Move Down", nullptr, false, (b + 1U) < count)) {
      action = BehaviourAction::MoveDown;
    }
    ImGui::Separator();
    if (menu_item(Symbol::Trash, "Remove Behaviour")) {
      action = BehaviourAction::Remove;
    }
    ImGui::EndPopup();
  }
  end_property();
  return action;
}

/// Runs `action` on behaviour `b` as one undoable command; true when the
/// list changed.
bool apply_behaviour_action(BehaviourAction action, runtime::Entity entity,
                            const ScriptComponent &script,
                            const ScriptPropertiesComponent &properties,
                            std::size_t b) noexcept {
  ScriptComponent edited = script;
  ScriptPropertiesComponent editedProperties = properties;
  bool changed = false;
  switch (action) {
  case BehaviourAction::MoveUp:
    changed = (b > 0U) && runtime::script_behaviour_swap(
                              &edited, &editedProperties, b, b - 1U);
    break;
  case BehaviourAction::MoveDown:
    changed = runtime::script_behaviour_swap(&edited, &editedProperties, b,
                                             b + 1U);
    break;
  case BehaviourAction::Remove:
    changed = runtime::script_behaviour_remove(&edited, &editedProperties, b);
    break;
  case BehaviourAction::None:
  default:
    break;
  }
  if (changed) {
    static_cast<void>(
        execute_script_behaviours_edit(entity, edited, editedProperties));
  }
  return changed;
}

/// Behaviour `b`'s rows: the script it runs as a Source reference, whether
/// it is enabled as a switch, then the fields its script declares. True
/// when the source or the switch changed `script`.
bool draw_behaviour_rows(runtime::Entity entity, ScriptComponent &script,
                         std::size_t b) noexcept {
  runtime::ScriptBehaviour &behaviour = script.behaviours[b];
  bool modified = false;
  char path[sizeof(behaviour.scriptPath)] = {};
  std::memcpy(path, behaviour.scriptPath, sizeof(path));
  if (draw_path_reference_picker("Source", path, sizeof(path), ".lua")) {
    ScriptComponent candidate = script;
    std::memcpy(candidate.behaviours[b].scriptPath, path, sizeof(path));
    if ((path[0] != '\0') && runtime::script_component_is_valid(candidate)) {
      std::memcpy(behaviour.scriptPath, path, sizeof(path));
      modified = true;
    } else {
      core::log_message(core::LogLevel::Warning, "editor",
                        "behaviour script not changed: the entity already "
                        "runs that script, or none was chosen (remove the "
                        "behaviour instead)");
    }
  }
  modified = switch_row("Enabled", &behaviour.enabled) || modified;
  explain_row("A behaviour that is off runs none of its script until it is on "
              "again.");
  draw_script_property_fields(entity, b, behaviour.scriptPath);
  return modified;
}

/// Add Behaviour, a dashed button whose menu lists the project's scripts;
/// a choice is appended as one undoable command. At the limit, the limit
/// is said instead.
void draw_add_behaviour(runtime::Entity entity, const ScriptComponent &script,
                        const ScriptPropertiesComponent &properties) noexcept {
  if (runtime::script_behaviour_count(script) >=
      runtime::kMaxScriptBehaviours) {
    ImGui::TextDisabled("An entity runs at most %u behaviours",
                        static_cast<unsigned>(runtime::kMaxScriptBehaviours));
    return;
  }
  if (dashed_button("Add Behaviour")) {
    g_addPath[0] = '\0';
    ImGui::OpenPopup("##add_behaviour");
  }
  // As wide as its button and as tall as its rows, which scroll where the
  // window has no room for them all.
  const float width = ImGui::GetItemRectSize().x;
  const float most = place_menu_by_item(380.0F);
  ImGui::SetNextWindowSizeConstraints(ImVec2(width, 0.0F), ImVec2(width, most));
  if (!ImGui::BeginPopup("##add_behaviour")) {
    return;
  }
  if (draw_path_choices(".lua", g_addPath, sizeof(g_addPath))) {
    ScriptComponent edited = script;
    if (runtime::script_behaviour_append(&edited, g_addPath)) {
      static_cast<void>(
          execute_script_behaviours_edit(entity, edited, properties));
    } else {
      core::log_message(core::LogLevel::Warning, "editor",
                        "behaviour not added: the entity already runs that "
                        "script");
    }
    g_addPath[0] = '\0';
    ImGui::CloseCurrentPopup();
  }
  ImGui::EndPopup();
}

} // namespace

bool ScriptBehavioursCommand::apply_state(
    bool scriptExists, bool propertiesExist,
    const ComponentEditSnapshot &snapshot) noexcept {
  const runtime::Entity target = resolve_command_target(entity, persistentId);
  ComponentEditSnapshot current{};
  const bool scriptWas =
      capture_component_snapshot(ComponentEditType::Script, target, &current);
  const bool propertiesWere = capture_component_snapshot(
      ComponentEditType::ScriptProperties, target, &current);
  if (!apply_component_snapshot(ComponentEditType::Script, target,
                                scriptExists, snapshot)) {
    return false;
  }
  // An entity without overrides holds no overrides component, so an
  // endpoint without one has nothing left to remove.
  if (!propertiesExist && !propertiesWere) {
    return true;
  }
  if (apply_component_snapshot(ComponentEditType::ScriptProperties, target,
                               propertiesExist, snapshot)) {
    return true;
  }
  // The overrides were refused: put the list back, so a failed command
  // never leaves half of its edit in the World.
  static_cast<void>(apply_component_snapshot(ComponentEditType::Script, target,
                                             scriptWas, current));
  return false;
}

bool execute_script_behaviours_edit(
    runtime::Entity entity, const ScriptComponent &script,
    const ScriptPropertiesComponent &properties) noexcept {
  runtime::World *world = editor_session().world;
  if ((world == nullptr) || !runtime::script_component_is_valid(script) ||
      !runtime::script_properties_are_valid(properties)) {
    return false;
  }
  inspector_commit_pending_edit();
  auto *cmd = allocate_command<ScriptBehavioursCommand>();
  if (cmd == nullptr) {
    core::log_message(core::LogLevel::Error, "editor",
                      "behaviour edit refused: it could not be recorded for "
                      "undo (out of memory)");
    return false;
  }
  cmd->entity = entity;
  cmd->persistentId = world->persistent_id(entity);
  cmd->scriptBeforeExists =
      capture_component_snapshot(ComponentEditType::Script, entity,
                                 &cmd->before);
  cmd->propertiesBeforeExists = capture_component_snapshot(
      ComponentEditType::ScriptProperties, entity, &cmd->before);
  cmd->propertiesAfterExists =
      cmd->propertiesBeforeExists || (properties.count > 0U);
  cmd->after = cmd->before;
  cmd->after.script = script;
  cmd->after.scriptProperties = properties;
  return editor_session().commandHistory.execute(cmd);
}

bool draw_script_behaviour_list(runtime::Entity entity,
                                ScriptComponent &script) noexcept {
  const std::size_t count = runtime::script_behaviour_count(script);
  const ScriptPropertiesComponent properties = current_properties(entity);
  bool modified = false;
  for (std::size_t b = 0U; b < count; ++b) {
    ImGui::PushID(static_cast<int>(b));
    if (count > 1U) {
      const BehaviourAction action =
          draw_behaviour_heading(script.behaviours[b], b, count);
      if (apply_behaviour_action(action, entity, script, properties, b)) {
        // The list on screen is stale from here; the next frame draws the
        // edited one.
        ImGui::PopID();
        return false;
      }
    }
    modified = draw_behaviour_rows(entity, script, b) || modified;
    ImGui::PopID();
  }
  draw_orphaned_values(entity, script, properties);
  draw_add_behaviour(entity, script, properties);
  return modified;
}

} // namespace engine::editor
