// Regression for #241's editor half: the quit-request bridge hook must
// route a live play session through the Stop flow (on_end_play dispatch
// and authored-world restore then follow the ordinary Stop machinery in
// the pipeline) before the unsaved-change check runs — before the fix,
// window-close during play left the session Playing and skipped the flow.
// A value applied to the authored scene during Play is unsaved work from
// then on (#1684), though the scene holds it only once Stop has restored
// it: closing the window and leaving the project ask about it, and Save
// writes it.

#include "editor_project_fixture.h"
#include "editor_scene_document_fixture.h"

#include "editor_live_edit.h"
#include "editor_play_mode.h"
#include "editor_scene_document.h"
#include "editor_session.h"
#include "engine/core/platform.h"
#include "engine/editor/editor.h"
#include "engine/runtime/scene_serializer.h"
#include "engine/runtime/world.h"

#include <cstdio>
#include <memory>
#include <new>

namespace {

int g_failures = 0;

#define CHECK(cond, msg)                                                     \
  do {                                                                       \
    if (!(cond)) {                                                           \
      std::fprintf(stderr, "FAIL: %s (line %d)\n", (msg), __LINE__);         \
      ++g_failures;                                                          \
    }                                                                        \
  } while (false)

using namespace engine::editor;
using engine::runtime::Entity;
using engine::runtime::RigidBody;
using engine::runtime::World;

constexpr const char *kScene = "assets/applied.scene";

/// The inverse mass of `world`'s one body, the entity saved as `id`; -1
/// without it.
float inverse_mass(const World &world,
                   engine::runtime::PersistentId id) noexcept {
  RigidBody body{};
  return world.get_rigid_body(world.find_entity_by_persistent_id(id), &body)
             ? body.inverseMass
             : -1.0F;
}

/// Plays the scene and applies `inverseMass` to the authored body.
void apply_during_play(World &world, engine::runtime::PersistentId id,
                       float inverseMass) noexcept {
  editor_session().liveEditEnabled = true;
  start_play_mode();
  const Entity body = world.find_entity_by_persistent_id(id);
  ComponentEditSnapshot edited{};
  edited.rigidBody.inverseMass = inverseMass;
  CHECK(apply_live_component_edit(body, ComponentEditType::RigidBody, edited) &&
            queue_apply_to_authored(body, ComponentEditType::RigidBody),
        "a value is applied to the authored scene during Play");
}

void check_applied_value_is_kept() {
  engine::tests::ScratchProject project("engine_quit_play_test_wd");
  World &world = project.world();
  const Entity body = world.create_scene_object();
  RigidBody light{};
  light.inverseMass = 1.0F;
  CHECK(project.ready() && world.add_rigid_body(body, light) &&
            perform_scene_save_as(kScene) && !scene_document_is_dirty(),
        "a saved scene of one body");
  const engine::runtime::PersistentId id = world.persistent_id(body);
  editor_session().initialized = true;

  apply_during_play(world, id, 4.0F);
  stop_play_mode();
  CHECK(!request_scene_project_switch("") && scene_document_prompt_open(),
        "leaving the project asks about an applied value");
  finish_play_stop();
  scene_document_prompt_choose_cancel();
  CHECK((inverse_mass(world, id) == 4.0F) && scene_document_is_dirty(),
        "Cancel stays with the value in the scene, unsaved");
  editor_session().commandHistory.undo();
  CHECK(!scene_document_is_dirty(), "and undo takes it out");

  apply_during_play(world, id, 2.0F);
  CHECK(!editor_handle_quit_request() && scene_document_prompt_open(),
        "closing the window asks about an applied value");
  finish_play_stop();
  CHECK(engine::core::is_platform_running(), "the editor has not quit yet");
  scene_document_prompt_choose_save();
  const std::unique_ptr<World> saved(new (std::nothrow) World());
  CHECK((saved != nullptr) && engine::runtime::load_scene(*saved, kScene) &&
            (inverse_mass(*saved, id) == 2.0F),
        "Save writes the applied value");
  CHECK(!engine::core::is_platform_running(), "and the editor quits");
  editor_session().initialized = false;
  editor_session().liveEditEnabled = false;
}

} // namespace

/// Runs this executable or test program.
int main() {
  std::unique_ptr<engine::runtime::World> world(
      new (std::nothrow) engine::runtime::World());
  CHECK(world != nullptr, "world allocation");

  editor_set_world(world.get());
  editor_session().initialized = true;

  start_play_mode();
  CHECK(editor_session().playState == PlayState::Playing,
        "session is playing before quit");

  // The production quit hook: clean document, so it must proceed — but
  // only after routing through the Stop flow.
  CHECK(editor_handle_quit_request(), "clean document proceeds with quit");
  CHECK(editor_session().playState == PlayState::Stopped,
        "quit request stopped the play session");
  // The restore waits for the pipeline, which finishes the Stop after the
  // end hooks; this host runs no frame, so it finishes it itself.
  CHECK(editor_session().playStopPending,
        "the quit owes the restore to the Stop's drain");
  finish_play_stop();
  CHECK(!editor_session().playStopPending &&
            !editor_session().worldRestoreFailed,
        "the authored world restored on the way out");

  editor_session().initialized = false;
  editor_set_world(nullptr);

  engine::core::PlatformConfig platform{};
  platform.headless = true;
  engine::tests::RecentScenesGuard recentGuard;
  if (!engine::core::initialize_platform(platform) ||
      !recentGuard.arm("editor_quit_play_user")) {
    return 2;
  }
  check_applied_value_is_kept();
  CHECK(recentGuard.disarm(), "the real recent-scenes lists are untouched");
  engine::core::shutdown_platform();

  if (g_failures != 0) {
    std::fprintf(stderr, "%d failure(s)\n", g_failures);
    return 1;
  }

  std::puts("editor_quit_play_test passed");
  return 0;
}
