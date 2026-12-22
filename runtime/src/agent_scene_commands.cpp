// Implements the console commands an agent reads and edits the running
// World's scene with (decision 0027), each entity in the scene file's own
// JSON (scene_entity_codec.h): entities lists them, entity_get shows one,
// entity_create, entity_set and entity_delete change them, scene_save
// writes the World as a scene, scene_open loads one, holding the agent's
// next call until it has replaced the World, and scenes lists the ones the
// project's document names. An entity is named by its persistent id, which
// a saved and reopened scene keeps. Through the editor bridge, an editor
// not in Play records each create, set and delete as one undo step, and
// its scene document does the opening and saving.

#include "agent_commands.h"

#include "engine/content/project_document.h"
#include "engine/core/console.h"
#include "engine/core/json.h"
#include "engine/core/text_parse.h"
#include "engine/engine_config.h"
#include "engine/runtime/editor_bridge.h"
#include "engine/runtime/scene_serializer.h"
#include "engine/runtime/sim_control.h"
#include "engine/runtime/world.h"
#include "engine/scripting/scripting.h"
#include "scene_entity_codec.h"

#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <memory>
#include <new>

namespace engine::runtime {

namespace {

using core::ConsoleArg;
using core::ConsoleCommandSpec;
using core::ConsoleValueType;

/// Most component keys one listing line names.
constexpr std::size_t kMaxListedKeys = 32U;

constexpr ConsoleArg kIdArgs[] = {
    {"id", ConsoleValueType::Integer, true,
     "The entity's persistent id, as entities lists it", true, 1.0,
     4294967295.0},
};
constexpr ConsoleArg kCreateArgs[] = {
    {"components", ConsoleValueType::Text, false,
     "Its components as a scene file writes them, a JSON object such as "
     "{\"name\":\"Crate\",\"Transform\":{\"position\":[0,1,0]}}",
     false, 0.0, 0.0},
};
constexpr ConsoleArg kSetArgs[] = {
    {"id", ConsoleValueType::Integer, true,
     "The entity's persistent id, as entities lists it", true, 1.0,
     4294967295.0},
    {"components", ConsoleValueType::Text, true,
     "The components to set, as a scene file writes them; each replaces "
     "the entity's component of that type",
     false, 0.0, 0.0},
};
constexpr ConsoleArg kSaveArgs[] = {
    {"path", ConsoleValueType::String, true,
     "The scene's path in the project, such as assets/level.scene", false, 0.0,
     0.0},
};
constexpr ConsoleArg kOpenArgs[] = {
    {"path", ConsoleValueType::String, true,
     "The scene's path in the project, such as assets/level.scene", false, 0.0,
     0.0},
    {"discard", ConsoleValueType::Boolean, false,
     "true drops the unsaved changes of the scene open in the editor, "
     "which refuses to open another over them without it",
     false, 0.0, 0.0},
};

constexpr ConsoleCommandSpec kListSpec{
    "entities", "List the World's entities: id, name and components",
    nullptr,    0U,
    ConsoleValueType::Integer, "How many entities are alive", false};
constexpr ConsoleCommandSpec kGetSpec{
    "entity_get",
    "Print an entity as a scene file writes it",
    kIdArgs,
    1U,
    ConsoleValueType::Integer,
    "The entity's persistent id",
    false};
constexpr ConsoleCommandSpec kCreateSpec{
    "entity_create",
    "Create an entity, with components as a scene file writes them",
    kCreateArgs,
    1U,
    ConsoleValueType::Integer,
    "The new entity's persistent id",
    true};
constexpr ConsoleCommandSpec kSetSpec{
    "entity_set",
    "Set an entity's components, as a scene file writes them; all or none",
    kSetArgs,
    2U,
    ConsoleValueType::Boolean,
    "True once every component is set",
    true};
constexpr ConsoleCommandSpec kDeleteSpec{
    "entity_delete", "Delete an entity",
    kIdArgs,         1U,
    ConsoleValueType::Boolean, "True once it is deleted", true};
constexpr ConsoleCommandSpec kSaveSpec{
    "scene_save",
    "Save the World as a scene file in the project; in the editor, not in "
    "Play, that file is then the open scene, as after Save As",
    kSaveArgs,
    1U,
    ConsoleValueType::Boolean,
    "True once the file is written",
    false};
constexpr ConsoleCommandSpec kOpenSpec{
    "scene_open",
    "Open a scene from the project in place of the World; the next call "
    "waits for it",
    kOpenArgs,
    2U,
    ConsoleValueType::Boolean,
    "True once it is open or its load is queued; entities shows what it "
    "loaded",
    true};
constexpr ConsoleCommandSpec kScenesSpec{
    "scenes",
    "List the open project's scenes, a line each in its document's order, "
    "the startup scene marked (startup)",
    nullptr,
    0U,
    ConsoleValueType::Integer,
    "How many scenes the project lists",
    false};

/// Parses `text` as a JSON object and applies it to `entity`; false, with
/// the console told why, when it is not one or is refused.
bool apply_text(World &world, Entity entity, const char *command,
                const char *text) noexcept {
  static core::JsonParser parser;
  char reason[160] = {};
  if (!parser.parse(text, std::strlen(text)) || (parser.root() == nullptr)) {
    std::snprintf(reason, sizeof(reason), "%s: the components are not JSON",
                  command);
    core::console_fail(reason);
    return false;
  }
  char error[128] = {};
  if (!apply_scene_components(world, entity, parser, *parser.root(), error,
                              sizeof(error))) {
    std::snprintf(reason, sizeof(reason), "%s refused: %s", command, error);
    core::console_fail(reason);
    return false;
  }
  return true;
}

/// Whether `path` names a scene file under the project's content: a
/// relative path under assets/ ending in .scene, with no "..".
bool scene_path_ok(const char *command, const char *path) noexcept {
  const std::size_t length = std::strlen(path);
  const bool ok = agent_path_stays_inside(path) &&
                  (std::strncmp(path, "assets/", 7U) == 0) && (length > 13U) &&
                  (std::strcmp(path + length - 6U, ".scene") == 0);
  if (!ok) {
    char text[128] = {};
    std::snprintf(text, sizeof(text),
                  "%s refused: the path must be assets/<name>.scene, with no "
                  "'..'",
                  command);
    core::console_fail(text);
  }
  return ok;
}

void cmd_entities(const char *const *, int, void *) noexcept {
  const World *world = agent_world_or_fail("entities");
  if (world == nullptr) {
    return;
  }
  std::int64_t count = 0;
  world->for_each_alive([&](Entity entity) {
    NameComponent name{};
    const bool named = world->get_name_component(entity, &name);
    const char *keys[kMaxListedKeys] = {};
    const std::size_t keyCount =
        scene_entity_component_keys(*world, entity, keys, kMaxListedKeys);
    char line[512] = {};
    int used = std::snprintf(line, sizeof(line), "%u %s:",
                             static_cast<unsigned>(world->persistent_id(entity)),
                             named ? name.name : "-");
    for (std::size_t i = 0U; (i < keyCount) && (i < kMaxListedKeys) &&
                             (used > 0) &&
                             (static_cast<std::size_t>(used) < sizeof(line));
         ++i) {
      used += std::snprintf(line + used, sizeof(line) - static_cast<std::size_t>(used),
                            " %s", keys[i]);
    }
    core::console_print(line);
    ++count;
  });
  core::console_return_integer(count);
}

void cmd_get(const char *const *args, int, void *) noexcept {
  const World *world = agent_world_or_fail("entity_get");
  const Entity entity = (world != nullptr)
                            ? agent_entity_or_fail(*world, "entity_get", args[1])
                            : kInvalidEntity;
  if (entity == kInvalidEntity) {
    return;
  }
  static core::JsonWriter writer;
  writer.reset();
  if (!write_scene_entity(*world, entity, writer) || !writer.ok()) {
    core::console_fail("entity_get: the entity could not be written");
    return;
  }
  core::console_print(writer.result());
  core::console_return_integer(
      static_cast<std::int64_t>(world->persistent_id(entity)));
}

/// Starts an edit of the entity `id` names that an editor not in Play
/// records as one undo step; whether it is recording.
bool begin_recorded(PersistentId id) noexcept {
  const EditorBridge *bridge = editor_bridge();
  return (bridge != nullptr) && (bridge->begin_agent_edit != nullptr) &&
         (bridge->end_agent_edit != nullptr) && bridge->begin_agent_edit(id);
}

/// Ends the edit begin_recorded started, when it is recording.
void end_recorded(bool recording, PersistentId id, bool applied) noexcept {
  if (recording) {
    editor_bridge()->end_agent_edit(id, applied);
  }
}

void cmd_create(const char *const *args, int argCount, void *) noexcept {
  World *world = agent_world_or_fail("entity_create");
  if (world == nullptr) {
    return;
  }
  const bool recording = begin_recorded(kInvalidPersistentId);
  const Entity entity = world->create_scene_object();
  bool applied = (entity != kInvalidEntity);
  if (!applied) {
    core::console_fail("entity_create: the World has no room for another");
  } else if ((argCount > 1) &&
             !apply_text(*world, entity, "entity_create", args[1])) {
    static_cast<void>(world->destroy_entity(entity));
    applied = false;
  }
  const PersistentId id = applied ? world->persistent_id(entity)
                                  : kInvalidPersistentId;
  end_recorded(recording, id, applied);
  if (applied) {
    core::console_return_integer(static_cast<std::int64_t>(id));
  }
}

void cmd_set(const char *const *args, int, void *) noexcept {
  World *world = agent_world_or_fail("entity_set");
  const Entity entity = (world != nullptr)
                            ? agent_entity_or_fail(*world, "entity_set", args[1])
                            : kInvalidEntity;
  if (entity == kInvalidEntity) {
    return;
  }
  const PersistentId id = world->persistent_id(entity);
  const bool recording = begin_recorded(id);
  const bool applied = apply_text(*world, entity, "entity_set", args[2]);
  end_recorded(recording, id, applied);
  if (applied) {
    core::console_return_boolean(true);
  }
}

void cmd_delete(const char *const *args, int, void *) noexcept {
  World *world = agent_world_or_fail("entity_delete");
  const Entity entity = (world != nullptr)
                            ? agent_entity_or_fail(*world, "entity_delete", args[1])
                            : kInvalidEntity;
  if (entity == kInvalidEntity) {
    return;
  }
  const PersistentId id = world->persistent_id(entity);
  const bool recording = begin_recorded(id);
  const bool applied = world->destroy_entity(entity);
  end_recorded(recording, id, applied);
  if (!applied) {
    core::console_fail("entity_delete: the World refused");
    return;
  }
  core::console_return_boolean(true);
}

/// Room for the editor's reason in the console's error text, after the
/// command's name.
constexpr std::size_t kEditorReasonBytes = 232U;

/// Fails `command` with the reason the editor gave.
void fail_with_reason(const char *command,
                      const char (&reason)[kEditorReasonBytes]) noexcept {
  char text[kEditorReasonBytes + 24U] = {};
  std::snprintf(text, sizeof(text), "%.12s refused: %s", command, reason);
  core::console_fail(text);
}

void cmd_save(const char *const *args, int, void *) noexcept {
  const World *world = agent_world_or_fail("scene_save");
  if ((world == nullptr) || !scene_path_ok("scene_save", args[1])) {
    return;
  }
  const EditorBridge *editor = editor_bridge();
  if ((editor != nullptr) && (editor->save_agent_scene != nullptr)) {
    char reason[kEditorReasonBytes] = {};
    if (!editor->save_agent_scene(args[1], reason, sizeof(reason))) {
      fail_with_reason("scene_save", reason);
      return;
    }
  } else if (!save_scene(*world, args[1])) {
    core::console_fail("scene_save: the scene could not be written; the log "
                       "says why");
    return;
  }
  core::console_return_boolean(true);
}

void cmd_open(const char *const *args, int argCount, void *) noexcept {
  if ((agent_world_or_fail("scene_open") == nullptr) ||
      !scene_path_ok("scene_open", args[1])) {
    return;
  }
  const EditorBridge *editor = editor_bridge();
  AgentSceneOpen opened = AgentSceneOpen::InPlay;
  if ((editor != nullptr) && (editor->open_agent_scene != nullptr)) {
    bool discard = false;
    if (argCount > 2) {
      static_cast<void>(core::parse_bool_token(args[2], &discard));
    }
    char reason[kEditorReasonBytes] = {};
    opened = editor->open_agent_scene(args[1], discard, reason, sizeof(reason));
    if (opened == AgentSceneOpen::Refused) {
      fail_with_reason("scene_open", reason);
      return;
    }
  }
  if ((opened == AgentSceneOpen::InPlay) &&
      !scripting::request_scene_load(args[1])) {
    core::console_fail("scene_open refused: another scene change is "
                       "pending, or the path does not fit");
    return;
  }
  core::console_return_boolean(true);
}

/// The scenes the project's document lists, read from the document on
/// disk, the list's one owner, rather than from a copy taken at open.
void cmd_scenes(const char *const *, int, void *) noexcept {
  const char *projectFile = active_config().projectFile;
  if ((projectFile == nullptr) || (projectFile[0] == '\0')) {
    core::console_fail("scenes: no project is open");
    return;
  }
  std::unique_ptr<content::ProjectDocument> document(
      new (std::nothrow) content::ProjectDocument());
  if ((document == nullptr) ||
      !content::read_project_document(projectFile, document.get())
           .has_value()) {
    core::console_fail("scenes: the project's document could not be read; "
                       "the log says why");
    return;
  }
  char line[content::kProjectPathCapacity + 16U] = {};
  for (std::size_t index = 0U; index < document->sceneCount; ++index) {
    const char *scene = document->scenes[index];
    std::snprintf(line, sizeof(line), "%s%s", scene,
                  (std::strcmp(scene, document->startupScene) == 0)
                      ? " (startup)"
                      : "");
    core::console_print(line);
  }
  core::console_return_integer(static_cast<std::int64_t>(document->sceneCount));
}

} // namespace

bool agent_scene_change_pending() noexcept {
  return scripting::has_pending_scene_op();
}

void register_agent_scene_commands() noexcept {
  static_cast<void>(core::console_register(kListSpec, &cmd_entities, nullptr));
  static_cast<void>(core::console_register(kGetSpec, &cmd_get, nullptr));
  static_cast<void>(core::console_register(kCreateSpec, &cmd_create, nullptr));
  static_cast<void>(core::console_register(kSetSpec, &cmd_set, nullptr));
  static_cast<void>(core::console_register(kDeleteSpec, &cmd_delete, nullptr));
  static_cast<void>(core::console_register(kSaveSpec, &cmd_save, nullptr));
  static_cast<void>(core::console_register(kOpenSpec, &cmd_open, nullptr));
  static_cast<void>(core::console_register(kScenesSpec, &cmd_scenes, nullptr));
}

} // namespace engine::runtime
