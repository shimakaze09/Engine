// Verifies that an agent's scene edits reach the editor's command history
// while it is not in Play (#1337): through the real agent commands and the
// editor bridge they register with, each of entity_set, entity_create and
// entity_delete is one undo step. Undo restores the scene file's own JSON
// of every entity exactly (a deleted parent's child included, under their
// persistent ids), redo reapplies it, and the scene reads as modified
// until the history is back where it was saved. A refused edit records
// nothing, and an edit in Play is not recorded.

#include "editor_agent_edits.h"
#include "editor_scene_document.h"
#include "editor_session.h"

#include <cstdio>
#include <memory>
#include <new>
#include <string>

#include "agent_commands.h"
#include "engine/core/console.h"
#include "engine/core/json.h"
#include "engine/core/logging.h"
#include "engine/runtime/editor_bridge.h"
#include "engine/runtime/sim_control.h"
#include "engine/runtime/world.h"
#include "scene_entity_codec.h"

#include "../test_harness.h"

namespace {

namespace ed = engine::editor;
namespace rt = engine::runtime;

engine::tests::TestContext g_tests;

/// The entity `id` names, as a scene file writes it; "" when none lives.
std::string scene_json(const rt::World &world, rt::PersistentId id) {
  const rt::Entity entity = world.find_entity_by_persistent_id(id);
  static engine::core::JsonWriter writer;
  writer.reset();
  if ((entity == rt::kInvalidEntity) ||
      !rt::write_scene_entity(world, entity, writer) || !writer.ok()) {
    return std::string();
  }
  return writer.result();
}

engine::core::ConsoleResult run(const std::string &line) {
  engine::core::ConsoleResult result{};
  static_cast<void>(engine::core::console_execute(line.c_str(), &result));
  return result;
}

std::size_t history_size() {
  return ed::editor_session().commandHistory.command_count();
}

void check_set(rt::World &world, rt::PersistentId id) {
  const std::string before = scene_json(world, id);
  g_tests.check(run("entity_set " + std::to_string(id) +
                    " {\"name\":\"Renamed\",\"Transform\":{\"position\":[1,2,3]}}")
                        .ok &&
                    (history_size() == 1U) && ed::scene_document_is_dirty(),
                "entity_set is one undo step and marks the scene modified");
  const std::string edited = scene_json(world, id);
  g_tests.check(ed::editor_session().commandHistory.undo() &&
                    (scene_json(world, id) == before) &&
                    !ed::scene_document_is_dirty(),
                "undo restores the entity exactly and the scene as saved");
  g_tests.check(ed::editor_session().commandHistory.redo() &&
                    (scene_json(world, id) == edited) && (edited != before),
                "redo reapplies the edit");
  g_tests.check(!run("entity_set " + std::to_string(id) +
                     " {\"NoSuchComponent\":{}}")
                         .ok &&
                    (history_size() == 1U),
                "a refused entity_set records nothing");
}

void check_create(rt::World &world) {
  const engine::core::ConsoleResult created =
      run("entity_create {\"name\":\"Made\"}");
  const auto id = static_cast<rt::PersistentId>(created.integer);
  const std::string made = scene_json(world, id);
  g_tests.check(created.ok && !made.empty() && (history_size() == 2U),
                "entity_create is one undo step");
  g_tests.check(ed::editor_session().commandHistory.undo() &&
                    scene_json(world, id).empty(),
                "undo removes the created entity");
  g_tests.check(ed::editor_session().commandHistory.redo() &&
                    (scene_json(world, id) == made),
                "redo re-creates it under the same id, unchanged");
}

void check_delete(rt::World &world, rt::PersistentId parent,
                  rt::PersistentId child) {
  const std::string parentBefore = scene_json(world, parent);
  const std::string childBefore = scene_json(world, child);
  g_tests.check(run("entity_delete " + std::to_string(parent)).ok &&
                    scene_json(world, parent).empty() &&
                    scene_json(world, child).empty(),
                "entity_delete removes the entity and its child");
  g_tests.check(ed::editor_session().commandHistory.undo() &&
                    (scene_json(world, parent) == parentBefore) &&
                    (scene_json(world, child) == childBefore),
                "undo restores both exactly, the child under its parent");
}

void check_play(rt::World &world, rt::PersistentId id) {
  const std::size_t recorded = history_size();
  ed::editor_session().playState = ed::PlayState::Playing;
  g_tests.check(run("entity_set " + std::to_string(id) +
                    " {\"name\":\"InPlay\"}")
                        .ok &&
                    (history_size() == recorded),
                "an edit in Play is not recorded");
  ed::editor_session().playState = ed::PlayState::Stopped;
  static_cast<void>(world);
}

} // namespace

int main() {
  std::unique_ptr<rt::World> world(new (std::nothrow) rt::World());
  if ((world == nullptr) || !engine::core::initialize_logging() ||
      !engine::core::initialize_console()) {
    return 1;
  }
  rt::Transform rootTransform{};
  const rt::Entity parent = world->create_scene_object(rootTransform);
  rt::Transform childTransform{};
  childTransform.parentId = world->persistent_id(parent);
  const rt::Entity child = world->create_scene_object(childTransform);
  ed::editor_session().world = world.get();
  ed::editor_session().playState = ed::PlayState::Stopped;
  ed::editor_session().document.savedHistoryToken =
      ed::editor_session().commandHistory.current_token();
  rt::publish_simulation(world.get(), 0U);
  rt::register_agent_commands();
  // The editor's own bridge table registers from editor.cpp, which this
  // test does not link; these are the two entries it carries.
  rt::EditorBridge bridge{};
  bridge.begin_agent_edit = &ed::begin_agent_edit;
  bridge.end_agent_edit = &ed::end_agent_edit;
  rt::set_editor_bridge(&bridge);
  const rt::PersistentId parentId = world->persistent_id(parent);
  check_set(*world, parentId);
  check_create(*world);
  check_delete(*world, parentId, world->persistent_id(child));
  check_play(*world, parentId);
  rt::set_editor_bridge(nullptr);
  rt::publish_simulation(nullptr, 0U);
  ed::editor_session().commandHistory.clear();
  ed::editor_session().world = nullptr;
  engine::core::shutdown_console();
  engine::core::shutdown_logging();
  return g_tests.finish("editor_agent_edits");
}
