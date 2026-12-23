// Implements the right-click menus of the Entities panel and the Scene
// view: the items on an entity and on empty space, and running what was
// chosen.

#include "editor_entity_menus.h"

#include "imgui.h"

#include "editor_facet_menus.h"
#include "editor_session.h"
#include "editor_symbols.h"

namespace engine::editor {

namespace {

/// Draws an action's item; `choice` records it when clicked.
void action_item(EditorAction action, EntityMenuChoice *choice) noexcept {
  if (editor_action_menu_item_clicked(action)) {
    choice->kind = EntityMenuChoice::Kind::Action;
    choice->action = action;
  }
}

/// Draws `creation`'s item; `choice` records it when clicked. Create Empty
/// is drawn as its action's row, whose chord makes the same entity.
void creation_item(const EntityCreation &creation,
                   EntityMenuChoice *choice) noexcept {
  const bool empty = creation.kind == EntityCreation::Kind::Empty;
  const bool clicked =
      empty ? editor_action_menu_item_clicked(EditorAction::CreateEmpty)
            : menu_item(creation.symbol, creation.name, nullptr, false,
                        world_is_editable());
  if (clicked) {
    choice->kind = EntityMenuChoice::Kind::Create;
    choice->creation = &creation;
  }
}

/// Draws the submenu `label` of the creations in `group`; `choice` records
/// the one clicked.
void creation_submenu(Symbol symbol, const char *label, CreationGroup group,
                      EntityMenuChoice *choice) noexcept {
  if (!begin_menu(symbol, label, world_is_editable())) {
    return;
  }
  for (const EntityCreation &creation : entity_creations()) {
    if (creation.group == group) {
      creation_item(creation, choice);
    }
  }
  ImGui::EndMenu();
}

/// Draws the submenu a group's creations sit in, by the group.
void group_submenu(CreationGroup group, EntityMenuChoice *choice) noexcept {
  switch (group) {
  case CreationGroup::Object3D:
    creation_submenu(Symbol::Mesh, "3D Object", group, choice);
    return;
  case CreationGroup::Light:
    creation_submenu(Symbol::Bulb, "Light", group, choice);
    return;
  case CreationGroup::Effects:
    creation_submenu(Symbol::Sparkle, "Effects", group, choice);
    return;
  case CreationGroup::Menu:
    return;
  }
}

} // namespace

EntityMenuChoice draw_creation_menu_items() noexcept {
  EntityMenuChoice choice{};
  CreationGroup before = CreationGroup::Menu;
  for (const EntityCreation &creation : entity_creations()) {
    if (creation.group == CreationGroup::Menu) {
      creation_item(creation, &choice);
    } else if (creation.group != before) {
      group_submenu(creation.group, &choice);
    }
    before = creation.group;
  }
  return choice;
}

EntityMenuChoice draw_entity_menu_items() noexcept {
  EntityMenuChoice choice{};
  for (const EditorAction action :
       {EditorAction::Copy, EditorAction::Paste, EditorAction::PasteAsChild,
        EditorAction::Duplicate, EditorAction::Delete}) {
    action_item(action, &choice);
  }
  ImGui::Separator();
  action_item(EditorAction::Rename, &choice);
  action_item(EditorAction::FrameSelected, &choice);
  ImGui::Separator();
  action_item(EditorAction::CreateEmptyChild, &choice);
  creation_submenu(Symbol::Mesh, "3D Object Child", CreationGroup::Object3D,
                   &choice);
  return choice;
}

EntityMenuChoice draw_empty_space_menu_items() noexcept {
  EntityMenuChoice choice = draw_creation_menu_items();
  ImGui::Separator();
  action_item(EditorAction::Paste, &choice);
  return choice;
}

bool create_from_menu(const EntityCreation &creation,
                      const EntitySpawnPlacement &placement) noexcept {
  const runtime::Entity created = execute_entity_creation(creation, placement);
  if (created == runtime::kInvalidEntity) {
    return false;
  }
  select_entity(created, false);
  return true;
}

bool run_entity_menu_choice(const EntityMenuChoice &choice,
                            const EntitySpawnPlacement &placement) noexcept {
  switch (choice.kind) {
  case EntityMenuChoice::Kind::Action:
    return run_editor_action(choice.action);
  case EntityMenuChoice::Kind::Create:
    return (choice.creation != nullptr) &&
           create_from_menu(*choice.creation, placement);
  case EntityMenuChoice::Kind::None:
    break;
  }
  return false;
}

} // namespace engine::editor
