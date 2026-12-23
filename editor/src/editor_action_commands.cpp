// Implements the action console commands declared in
// editor_action_commands.h over the action table and the creation menus'
// own runners, so a command does exactly what the menu item does.

#include "editor_action_commands.h"

#include "editor_asset_documents.h"
#include "editor_entity_creations.h"
#include "editor_entity_menus.h"
#include "editor_scene_document.h"
#include "editor_session.h"
#include "editor_shortcuts.h"
#include "engine/core/console.h"
#include "engine/runtime/world.h"

#include <cstdint>
#include <cstdio>

namespace engine::editor {

namespace {

using core::ConsoleArg;
using core::ConsoleCommandSpec;
using core::ConsoleValueType;

constexpr ConsoleArg kActionArgs[] = {
    {"id", ConsoleValueType::String, true,
     "The action's stable id, as actions lists it, such as edit.undo",
     false, 0.0, 0.0},
};

constexpr ConsoleArg kCreateArgs[] = {
    {"what", ConsoleValueType::String, true,
     "The menu item's name, a space written as _: empty, cube, sphere, "
     "cylinder, capsule, pyramid, plane, camera, directional_light, "
     "point_light, spot_light, sky_light, particle_emitter, decal, fog, "
     "post_volume, reflection_probe or audio_source",
     false, 0.0, 0.0},
};

constexpr ConsoleCommandSpec kActionsSpec{
    "actions",
    "List the editor's actions, a line each: id, label, and whether it can "
    "run now",
    nullptr,
    0U,
    ConsoleValueType::Integer,
    "How many actions there are",
    false};

constexpr ConsoleCommandSpec kActionSpec{
    "action",
    "Run an editor action by id, as its menu item does",
    kActionArgs,
    1U,
    ConsoleValueType::Boolean,
    "True when the action ran",
    false};

constexpr ConsoleCommandSpec kCreateSpec{
    "create",
    "Create what the creation menu's item of that name makes, as one "
    "undoable step, and select it",
    kCreateArgs,
    1U,
    ConsoleValueType::Integer,
    "The new entity's persistent id",
    false};

/// Why `action` would wait on a person now, naming what an agent runs
/// instead; nullptr when it runs unattended.
const char *needs_person(EditorAction action) noexcept {
  switch (action) {
  case EditorAction::NewScene:
    return scene_document_is_dirty()
               ? "it would ask whether to save the unsaved changes; run "
                 "file.save or scene_save first"
               : nullptr;
  case EditorAction::SaveScene:
    return (editor_session().document.hasPath ||
            (asset_document_save_target().document != nullptr))
               ? nullptr
               : "the scene has no file yet, so it would open Save As; run "
                 "scene_save with a path";
  case EditorAction::OpenScene:
    return "it opens a file dialog; run scene_open with a path";
  case EditorAction::SaveSceneAs:
    return "it opens a file dialog; run scene_save with a path";
  case EditorAction::Exit:
    // The editor refuses `quit` for the same reason.
    return "the editor closes only through its unsaved-change check";
  case EditorAction::Rename:
    return "it starts typing a name in place; run entity_set with a name";
  default:
    return nullptr;
  }
}

/// Why the file.save just run wrote nothing; nullptr when it wrote the
/// scene. The prompt it opened over an outside change is closed again,
/// since the reason gives an agent the same choice; `promptWasOpen` keeps
/// one a person already had open.
const char *save_failure(bool promptWasOpen) noexcept {
  if (scene_document_conflict_open()) {
    if (!promptWasOpen) {
      scene_document_conflict_choose_cancel();
    }
    return "the file changed on disk since it was opened; run scene_save "
           "with its path to overwrite it, or scene_open with discard true "
           "to read it again";
  }
  const char *error = scene_document_last_error();
  return (error[0] != '\0') ? error : nullptr;
}

void cmd_actions(const char *const *, int, void *) noexcept {
  const std::size_t count = editor_shortcut_count();
  for (std::size_t i = 0U; i < count; ++i) {
    const EditorShortcut &row = editor_shortcut_at(i);
    char line[160] = {};
    std::snprintf(line, sizeof(line), "%s %s (%s)", row.id,
                  editor_action_label(row.action),
                  editor_action_enabled(row.action) ? "enabled" : "disabled");
    core::console_print(line);
  }
  core::console_return_integer(static_cast<std::int64_t>(count));
}

void cmd_action(const char *const *args, int, void *) noexcept {
  EditorAction action = EditorAction::Count;
  char reason[256] = {};
  if (!find_editor_action(args[1], &action)) {
    std::snprintf(reason, sizeof(reason),
                  "action: no action has the id '%.64s'; actions lists them",
                  args[1]);
    core::console_fail(reason);
    return;
  }
  const char *person = needs_person(action);
  if (person != nullptr) {
    std::snprintf(reason, sizeof(reason), "action: %s needs a person: %s",
                  args[1], person);
    core::console_fail(reason);
    return;
  }
  const bool promptWasOpen = scene_document_conflict_open();
  const AssetDocumentRef asset = (action == EditorAction::SaveScene)
                                     ? asset_document_save_target()
                                     : AssetDocumentRef{};
  if (!run_editor_action(action)) {
    if (asset.document != nullptr) {
      std::snprintf(reason, sizeof(reason),
                    "action: file.save wrote nothing: %.200s",
                    asset.document->lastSaveError);
      core::console_fail(reason);
      return;
    }
    std::snprintf(reason, sizeof(reason), "action: %s cannot run now",
                  args[1]);
    core::console_fail(reason);
    return;
  }
  const bool savedScene =
      (action == EditorAction::SaveScene) && (asset.document == nullptr);
  const char *unsaved = savedScene ? save_failure(promptWasOpen) : nullptr;
  if (unsaved != nullptr) {
    std::snprintf(reason, sizeof(reason), "action: %.24s wrote nothing: %.200s",
                  args[1], unsaved);
    core::console_fail(reason);
    return;
  }
  core::console_return_boolean(true);
}

void cmd_create(const char *const *args, int, void *) noexcept {
  const EntityCreation *creation = find_entity_creation(args[1]);
  if (creation == nullptr) {
    char reason[160] = {};
    std::snprintf(reason, sizeof(reason),
                  "create: '%.40s' is not something the creation menu makes",
                  args[1]);
    core::console_fail(reason);
    return;
  }
  const runtime::World *world = editor_session().world;
  if ((world == nullptr) || !world_is_editable() ||
      !create_from_menu(*creation, {})) {
    core::console_fail("create: the scene cannot be edited now");
    return;
  }
  core::console_return_integer(
      static_cast<std::int64_t>(world->persistent_id(selected_entity())));
}

} // namespace

bool register_action_commands() noexcept {
  const bool actions =
      core::console_register(kActionsSpec, &cmd_actions, nullptr);
  const bool action = core::console_register(kActionSpec, &cmd_action, nullptr);
  const bool create = core::console_register(kCreateSpec, &cmd_create, nullptr);
  return actions && action && create;
}

} // namespace engine::editor
