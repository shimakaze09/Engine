// Verifies the unsaved-change confirm-prompt state machine (issue #158):
// New/Open/quit run immediately on a clean document, dirty documents arm
// the Save/Discard/Cancel prompt instead, Cancel leaves everything
// untouched, Discard proceeds without saving (leaving the project too:
// the switch is requested only once the prompt resolves), and Save either
// saves in place (titled document) or resolves through the async Save As
// dialog handoff (untitled document) before continuing the deferred
// action. A failed Save keeps the prompt armed instead of silently losing
// the pending action. It also pins the dialog-session boundary (audit #390):
// a native dialog result that arrives after its session was retired is
// discarded, a fresh dialog afterwards completes normally, and request
// records are never reused while a callback may still write them. ImGui
// draw code is out of scope here (exempt per CLAUDE.md); every check
// below drives the production functions the panel calls, not a copy.

#include "editor_commands.h"
#include "editor_scene_document.h"
#include "editor_scene_document_fixture.h"
#include "editor_session.h"
#include "engine/core/platform.h"
#include "engine/editor/editor.h"
#include "engine/project.h"
#include "engine/runtime/scene_serializer.h"
#include "engine/runtime/world.h"
#include "platform_file_dialogs_test_hooks.h"

#include <cstdio>
#include <cstring>
#include <filesystem>
#include <memory>
#include <new>
#include <string>
#include <system_error>

namespace {

using namespace engine::editor;
using namespace engine::runtime;

/// Absolute scratch root nested under the real editor asset root so
/// perform_scene_save_as's production jail check accepts these paths.
bool scratch_root(char *out, std::size_t capacity) noexcept {
  std::error_code ec{};
  const std::filesystem::path resolved = std::filesystem::weakly_canonical(
      std::filesystem::path("assets/engine_scene_document_prompt_test"), ec);
  if (ec) {
    return false;
  }
  // In the engine's one spelling, '/' separators: a scripted dialog
  // delivers its answer that way, so the document's path compares equal to
  // the path the test answered with on Windows too.
  const std::string asString = resolved.generic_string();
  const int written = std::snprintf(out, capacity, "%s", asString.c_str());
  return (written > 0) && (static_cast<std::size_t>(written) < capacity);
}

bool ensure_scratch_root() noexcept {
  char root[900] = {};
  if (!scratch_root(root, sizeof(root))) {
    return false;
  }
  std::error_code ec{};
  std::filesystem::create_directories(std::filesystem::path(root), ec);
  return !ec;
}

bool make_scratch_path(const char *leaf, char *out,
                       std::size_t capacity) noexcept {
  char root[900] = {};
  if (!scratch_root(root, sizeof(root))) {
    return false;
  }
  const int written = std::snprintf(out, capacity, "%s/%s", root, leaf);
  return (written > 0) && (static_cast<std::size_t>(written) < capacity);
}

Entity add_named_entity(World &world, const char *name) noexcept {
  const Entity entity = world.create_scene_object();
  if (entity == kInvalidEntity) {
    return kInvalidEntity;
  }
  NameComponent nameComponent{};
  std::snprintf(nameComponent.name, sizeof(nameComponent.name), "%s", name);
  if (!world.add_name_component(entity, nameComponent)) {
    return kInvalidEntity;
  }
  return entity;
}

bool push_transform_edit(World &world, Entity entity) noexcept {
  auto *command = new (std::nothrow) TransformEditCommand();
  if (command == nullptr) {
    return false;
  }
  command->entity = entity;
  command->persistentId = world.persistent_id(entity);
  command->oldTransform = Transform{};
  command->newTransform.position = engine::math::Vec3(1.0F, 0.0F, 0.0F);
  return editor_session().commandHistory.execute(command);
}

/// The dialog that `ask`, a call the editor's menus or its prompt make,
/// leaves the document waiting for, to be answered here and not by a user;
/// kNoFileDialog when it asked for none.
engine::core::FileDialogTicket dialog_of(void (*ask)()) noexcept {
  const engine::core::FileDialogTicket before =
      editor_session().document.activeDialog;
  engine::core::platform_set_scripted_file_dialogs(true);
  ask();
  engine::core::platform_set_scripted_file_dialogs(false);
  const engine::core::FileDialogTicket after =
      editor_session().document.activeDialog;
  return (after == before) ? engine::core::kNoFileDialog : after;
}

/// Gives a dialog's answer as the system does: the path the user chose, or
/// null for Cancel. The document hears of it when it next polls.
void answer(engine::core::FileDialogTicket dialog, const char *path) noexcept {
  static_cast<void>(
      engine::core::platform_answer_scripted_file_dialog(dialog, path));
}

/// EXPECTATION: New/Open run immediately (no prompt) when the document is
/// already clean.
int check_clean_document_actions_run_immediately() {
  if (!ensure_scratch_root()) {
    return 1;
  }
  char openTarget[512] = {};
  if (!make_scratch_path("open_target.json", openTarget, sizeof(openTarget))) {
    return 2;
  }
  static_cast<void>(std::remove(openTarget));

  std::unique_ptr<World> writer(new (std::nothrow) World());
  if ((writer == nullptr) ||
      (add_named_entity(*writer, "FromDisk") == kInvalidEntity) ||
      !save_scene(*writer, openTarget)) {
    return 3;
  }

  std::unique_ptr<World> world(new (std::nothrow) World());
  if (world == nullptr) {
    return 4;
  }
  editor_set_world(world.get());

  request_scene_new(); // no-op-ish: already untitled/clean/empty
  if (scene_document_prompt_open()) {
    editor_set_world(nullptr);
    return 5;
  }

  request_scene_open(openTarget);
  const bool ok = !scene_document_prompt_open() && scene_document_has_path() &&
                  (std::strcmp(scene_document_path(), openTarget) == 0) &&
                  (world->find_entity_by_name("FromDisk") != kInvalidEntity);
  editor_set_world(nullptr);
  return ok ? 0 : 6;
}

/// EXPECTATION: a dirty document arms the prompt instead of performing
/// New immediately; Cancel closes it without touching anything, and the
/// action can be re-armed afterward (proving Cancel leaves no stale
/// pending state behind).
int check_dirty_new_arms_prompt_and_cancel_restores() {
  std::unique_ptr<World> world(new (std::nothrow) World());
  if (world == nullptr) {
    return 1;
  }
  editor_set_world(world.get());

  const Entity entity = add_named_entity(*world, "Keep");
  if ((entity == kInvalidEntity) || !push_transform_edit(*world, entity)) {
    editor_set_world(nullptr);
    return 2;
  }

  request_scene_new();
  if (!scene_document_prompt_open() || (world->alive_entity_count() == 0U)) {
    editor_set_world(nullptr);
    return 3;
  }

  scene_document_prompt_choose_cancel();
  if (scene_document_prompt_open() || (world->alive_entity_count() == 0U) ||
      !scene_document_is_dirty()) {
    editor_set_world(nullptr);
    return 4;
  }

  // Re-arms cleanly: no leftover pending action from the canceled attempt.
  request_scene_new();
  const bool ok = scene_document_prompt_open();
  scene_document_prompt_choose_cancel();
  editor_set_world(nullptr);
  return ok ? 0 : 5;
}

/// EXPECTATION: Discard proceeds with the pending action without saving.
int check_dirty_new_discard_performs_new() {
  std::unique_ptr<World> world(new (std::nothrow) World());
  if (world == nullptr) {
    return 1;
  }
  editor_set_world(world.get());

  const Entity entity = add_named_entity(*world, "Discarded");
  if ((entity == kInvalidEntity) || !push_transform_edit(*world, entity)) {
    editor_set_world(nullptr);
    return 2;
  }

  request_scene_new();
  if (!scene_document_prompt_open()) {
    editor_set_world(nullptr);
    return 3;
  }

  scene_document_prompt_choose_discard();
  const bool ok = !scene_document_prompt_open() &&
                  (world->alive_entity_count() == 0U) &&
                  !scene_document_has_path() && !scene_document_is_dirty();
  editor_set_world(nullptr);
  return ok ? 0 : 4;
}

/// EXPECTATION: choosing Save on a titled, dirty document saves in place
/// (no dialog needed) and then continues the deferred Open, which leaves
/// the opened scene the most recent one, as an Open with no prompt does.
int check_dirty_open_save_continues_with_titled_document() {
  if (!ensure_scratch_root()) {
    return 1;
  }
  char currentPath[512] = {};
  char targetPath[512] = {};
  if (!make_scratch_path("current.json", currentPath, sizeof(currentPath)) ||
      !make_scratch_path("target.json", targetPath, sizeof(targetPath))) {
    return 2;
  }
  static_cast<void>(std::remove(currentPath));
  static_cast<void>(std::remove(targetPath));

  std::unique_ptr<World> targetWriter(new (std::nothrow) World());
  if ((targetWriter == nullptr) ||
      (add_named_entity(*targetWriter, "TargetEntity") == kInvalidEntity) ||
      !save_scene(*targetWriter, targetPath)) {
    return 3;
  }

  std::unique_ptr<World> world(new (std::nothrow) World());
  if (world == nullptr) {
    return 4;
  }
  editor_set_world(world.get());

  const Entity entity = add_named_entity(*world, "CurrentEntity");
  if ((entity == kInvalidEntity) || !perform_scene_save_as(currentPath) ||
      !push_transform_edit(*world, entity)) {
    editor_set_world(nullptr);
    return 5;
  }
  if (!scene_document_is_dirty()) {
    editor_set_world(nullptr);
    return 6;
  }

  request_scene_open(targetPath);
  if (!scene_document_prompt_open()) {
    editor_set_world(nullptr);
    return 7;
  }

  scene_document_prompt_choose_save();
  const bool ok =
      !scene_document_prompt_open() && !scene_document_is_dirty() &&
      scene_document_has_path() &&
      (std::strcmp(scene_document_path(), targetPath) == 0) &&
      (world->find_entity_by_name("TargetEntity") != kInvalidEntity);
  editor_set_world(nullptr);
  if (!ok) {
    return 8;
  }
  char target[kMaxRecentPathLength] = {};
  char current[kMaxRecentPathLength] = {};
  if (!recent_scene_entry(targetPath, target, sizeof(target)) ||
      !recent_scene_entry(currentPath, current, sizeof(current)) ||
      (std::strcmp(recent_scene_at(0U), target) != 0) ||
      (std::strcmp(recent_scene_at(1U), current) != 0)) {
    return 10;
  }

  // The resave to currentPath before switching must have actually landed
  // on disk (not just cleared the in-memory dirty flag).
  std::unique_ptr<World> verifyWorld(new (std::nothrow) World());
  if ((verifyWorld == nullptr) || !load_scene(*verifyWorld, currentPath) ||
      (verifyWorld->find_entity_by_name("CurrentEntity") == kInvalidEntity)) {
    return 9;
  }
  return 0;
}

/// EXPECTATION: choosing Save on an untitled, dirty document defers to a
/// Save As dialog; simulating that dialog's async result (without
/// invoking the real native picker) exercises the exact production
/// continuation path: the document is saved to disk, and then New still
/// resets the active document back to a fresh Untitled Scene — saving
/// answers "keep my work", not "make the saved file the new document".
int check_dirty_new_save_as_continuation_via_simulated_dialog() {
  if (!ensure_scratch_root()) {
    return 1;
  }
  char untitledSavePath[512] = {};
  if (!make_scratch_path("untitled_save_target.json", untitledSavePath,
                         sizeof(untitledSavePath))) {
    return 2;
  }
  static_cast<void>(std::remove(untitledSavePath));

  std::unique_ptr<World> world(new (std::nothrow) World());
  if (world == nullptr) {
    return 3;
  }
  editor_set_world(world.get());

  const Entity entity = add_named_entity(*world, "UntitledEntity");
  if ((entity == kInvalidEntity) || !push_transform_edit(*world, entity)) {
    editor_set_world(nullptr);
    return 4;
  }
  if (scene_document_has_path()) {
    editor_set_world(nullptr);
    return 5;
  }

  request_scene_new();
  if (!scene_document_prompt_open()) {
    editor_set_world(nullptr);
    return 6;
  }

  // An untitled document's Save opens a Save As dialog, whose answer
  // scene_document_poll_dialog_result() takes on to the action that waits.
  const engine::core::FileDialogTicket request =
      dialog_of(&scene_document_prompt_choose_save);
  if (request == engine::core::kNoFileDialog) {
    editor_set_world(nullptr);
    return 9;
  }
  answer(request, untitledSavePath);
  scene_document_poll_dialog_result();

  const bool ok =
      !scene_document_prompt_open() && !scene_document_has_path() &&
      !scene_document_is_dirty() && (world->alive_entity_count() == 0U) &&
      (std::strcmp(scene_document_display_name(), "Untitled Scene") == 0);
  editor_set_world(nullptr);
  if (!ok) {
    return 7;
  }

  std::unique_ptr<World> verifyWorld(new (std::nothrow) World());
  if ((verifyWorld == nullptr) || !load_scene(*verifyWorld, untitledSavePath) ||
      (verifyWorld->find_entity_by_name("UntitledEntity") == kInvalidEntity)) {
    return 8;
  }
  return 0;
}

/// EXPECTATION: a save failure at prompt-resolution time keeps the prompt
/// armed (and the pending action intact) instead of silently dropping it
/// or proceeding as if the save had succeeded.
int check_save_failure_keeps_prompt_armed() {
  std::unique_ptr<World> world(new (std::nothrow) World());
  if (world == nullptr) {
    return 1;
  }
  editor_set_world(world.get());

  const Entity entity = add_named_entity(*world, "Unwritable");
  if ((entity == kInvalidEntity) || !push_transform_edit(*world, entity)) {
    editor_set_world(nullptr);
    return 2;
  }

  // Force a titled document whose path cannot be written (no such
  // directory) without exercising the real Save As dialog.
  SceneDocumentState &doc = editor_session().document;
  std::snprintf(doc.path, sizeof(doc.path),
                "/engine_scene_document_prompt_test_nonexistent_dir/x.json");
  doc.hasPath = true;

  request_scene_open("/also/does/not/matter.json"); // arms Save/Discard/Cancel
  if (!scene_document_prompt_open()) {
    editor_set_world(nullptr);
    return 3;
  }

  scene_document_prompt_choose_save();
  const bool ok = scene_document_prompt_open() &&
                  (scene_document_last_error()[0] != '\0') &&
                  scene_document_is_dirty();
  editor_set_world(nullptr);
  return ok ? 0 : 4;
}

/// EXPECTATION: leaving the project is gated like quitting: on a clean
/// document request_scene_project_switch() allows the switch at once and
/// requests nothing itself; on a dirty one it arms the prompt, Cancel
/// requests nothing, and Discard requests the switch to the path given.
int check_project_switch_gate_defers_while_dirty() {
  std::unique_ptr<World> world(new (std::nothrow) World());
  if (world == nullptr) {
    return 1;
  }
  editor_set_world(world.get());
  char taken[engine::kProjectOsPathCapacity] = {};
  bool toHub = false;
  if (!request_scene_project_switch("next/game.project") ||
      engine::take_project_switch(taken, sizeof(taken), &toHub)) {
    editor_set_world(nullptr);
    return 2; // clean: the caller switches, nothing is requested here
  }
  const Entity entity = add_named_entity(*world, "SwitchGuard");
  if ((entity == kInvalidEntity) || !push_transform_edit(*world, entity) ||
      request_scene_project_switch("next/game.project") ||
      !scene_document_prompt_open()) {
    editor_set_world(nullptr);
    return 3; // dirty: the prompt holds the switch back
  }
  scene_document_prompt_choose_cancel();
  if (engine::take_project_switch(taken, sizeof(taken), &toHub)) {
    editor_set_world(nullptr);
    return 4;
  }
  if (request_scene_project_switch("") || !scene_document_prompt_open()) {
    editor_set_world(nullptr);
    return 5;
  }
  scene_document_prompt_choose_discard();
  const bool ok = !scene_document_prompt_open() &&
                  engine::take_project_switch(taken, sizeof(taken), &toHub) &&
                  (taken[0] == '\0') && toHub;
  // The platform quit the request raised belongs to no platform here.
  editor_set_world(nullptr);
  return ok ? 0 : 6;
}

/// EXPECTATION: the runtime quit-gate contract: request_scene_quit()
/// returns true immediately on a clean document; on a dirty document it
/// returns false and arms the same prompt, Cancel leaves the world/
/// document untouched, and Discard closes the prompt without touching
/// the world (only the deferred platform-quit call itself, which is
/// runtime glue outside this layer's contract).
int check_quit_gate_defers_while_dirty() {
  std::unique_ptr<World> world(new (std::nothrow) World());
  if (world == nullptr) {
    return 1;
  }
  editor_set_world(world.get());

  if (!request_scene_quit()) {
    editor_set_world(nullptr);
    return 2; // clean document must allow an immediate quit
  }

  const Entity entity = add_named_entity(*world, "QuitGuard");
  if ((entity == kInvalidEntity) || !push_transform_edit(*world, entity)) {
    editor_set_world(nullptr);
    return 3;
  }

  if (request_scene_quit()) {
    editor_set_world(nullptr);
    return 4; // dirty document must defer, not allow immediate quit
  }
  if (!scene_document_prompt_open()) {
    editor_set_world(nullptr);
    return 5;
  }

  scene_document_prompt_choose_cancel();
  if (scene_document_prompt_open() || (world->alive_entity_count() == 0U)) {
    editor_set_world(nullptr);
    return 6;
  }

  if (request_scene_quit()) {
    editor_set_world(nullptr);
    return 7;
  }
  scene_document_prompt_choose_discard();
  const bool ok = !scene_document_prompt_open() &&
                  (world->alive_entity_count() != 0U) &&
                  scene_document_is_dirty();
  editor_set_world(nullptr);
  return ok ? 0 : 8;
}

/// Writes a scene holding one named entity to `path`; false on failure.
bool write_scene_with_entity(const char *path, const char *name) noexcept {
  static_cast<void>(std::remove(path));
  std::unique_ptr<World> writer(new (std::nothrow) World());
  return (writer != nullptr) &&
         (add_named_entity(*writer, name) != kInvalidEntity) &&
         save_scene(*writer, path);
}

/// EXPECTATION (audit #390): a native dialog result that arrives after
/// the session that opened it was shut down is discarded — it neither
/// opens the chosen scene into the later session's World nor saves the
/// later session's World to the chosen path — and the later session
/// waits on no dialog afterwards. Red on base: the callback published
/// into process-global session storage and the next poll acted on it.
int check_retired_dialog_result_is_discarded() {
  if (!ensure_scratch_root()) {
    return 1;
  }
  char staleOpen[512] = {};
  char staleSave[512] = {};
  if (!make_scratch_path("stale_open.json", staleOpen, sizeof(staleOpen)) ||
      !make_scratch_path("stale_save.json", staleSave, sizeof(staleSave)) ||
      !write_scene_with_entity(staleOpen, "FromRetiredSession")) {
    return 2;
  }
  static_cast<void>(std::remove(staleSave));

  // First session: an Open dialog is outstanding when the editor shuts
  // down (shutdown_editor runs scene_document_retire_dialogs).
  std::unique_ptr<World> first(new (std::nothrow) World());
  if (first == nullptr) {
    return 3;
  }
  editor_set_world(first.get());
  const engine::core::FileDialogTicket staleOpenRequest =
      dialog_of(&request_open_scene_dialog);
  if (staleOpenRequest == engine::core::kNoFileDialog) {
    editor_set_world(nullptr);
    return 4;
  }
  scene_document_retire_dialogs();
  editor_set_world(nullptr);

  // Later session in the same process, then the delayed callback.
  std::unique_ptr<World> later(new (std::nothrow) World());
  if (later == nullptr) {
    return 5;
  }
  editor_set_world(later.get());
  answer(staleOpenRequest, staleOpen);
  scene_document_poll_dialog_result();
  if ((later->find_entity_by_name("FromRetiredSession") != kInvalidEntity) ||
      scene_document_has_path() ||
      (editor_session().document.dialogPendingKind != SceneDialogKind::None)) {
    editor_set_world(nullptr);
    return 6;
  }

  // Same for Save As: the retired dialog's path must not receive the
  // later session's World.
  if (add_named_entity(*later, "LaterEntity") == kInvalidEntity) {
    editor_set_world(nullptr);
    return 7;
  }
  const engine::core::FileDialogTicket staleSaveRequest =
      dialog_of(&request_save_scene_as);
  if (staleSaveRequest == engine::core::kNoFileDialog) {
    editor_set_world(nullptr);
    return 8;
  }
  scene_document_retire_dialogs();
  editor_set_world(nullptr);

  std::unique_ptr<World> third(new (std::nothrow) World());
  if ((third == nullptr) ||
      (add_named_entity(*third, "ThirdEntity") == kInvalidEntity)) {
    return 9;
  }
  editor_set_world(third.get());
  answer(staleSaveRequest, staleSave);
  scene_document_poll_dialog_result();
  std::error_code ec{};
  const bool ok =
      !std::filesystem::exists(staleSave, ec) && !scene_document_has_path() &&
      (editor_session().document.dialogPendingKind == SceneDialogKind::None);
  editor_set_world(nullptr);
  return ok ? 0 : 10;
}

/// EXPECTATION (audit #390): after a retirement a fresh dialog still
/// completes normally, and a retired dialog's late result cannot hijack
/// the fresh request even when it arrives while that request is
/// outstanding — accepted and cancelled results alike.
int check_fresh_dialog_after_retire_completes() {
  if (!ensure_scratch_root()) {
    return 1;
  }
  char stalePath[512] = {};
  char freshPath[512] = {};
  if (!make_scratch_path("stale_late.json", stalePath, sizeof(stalePath)) ||
      !make_scratch_path("fresh_open.json", freshPath, sizeof(freshPath)) ||
      !write_scene_with_entity(stalePath, "StaleLate") ||
      !write_scene_with_entity(freshPath, "FreshOpen")) {
    return 2;
  }

  std::unique_ptr<World> world(new (std::nothrow) World());
  if (world == nullptr) {
    return 3;
  }
  editor_set_world(world.get());
  const engine::core::FileDialogTicket stale =
      dialog_of(&request_open_scene_dialog);
  if (stale == engine::core::kNoFileDialog) {
    editor_set_world(nullptr);
    return 4;
  }
  scene_document_retire_dialogs();

  const engine::core::FileDialogTicket fresh =
      dialog_of(&request_open_scene_dialog);
  if ((fresh == engine::core::kNoFileDialog) || (fresh == stale)) {
    editor_set_world(nullptr);
    return 5;
  }
  // The retired dialog reports late, while the fresh one is outstanding.
  answer(stale, stalePath);
  scene_document_poll_dialog_result();
  if ((world->find_entity_by_name("StaleLate") != kInvalidEntity) ||
      (editor_session().document.dialogPendingKind != SceneDialogKind::Open)) {
    editor_set_world(nullptr);
    return 6;
  }
  answer(fresh, freshPath);
  scene_document_poll_dialog_result();
  if ((world->find_entity_by_name("FreshOpen") == kInvalidEntity) ||
      (std::strcmp(scene_document_path(), freshPath) != 0)) {
    editor_set_world(nullptr);
    return 7;
  }

  // Cancelled results: a retired cancel must not cancel the later
  // session's pending action, while the current session's cancel does.
  request_scene_new();
  const Entity unsaved = add_named_entity(*world, "Unsaved");
  if ((unsaved == kInvalidEntity) || !push_transform_edit(*world, unsaved)) {
    editor_set_world(nullptr);
    return 15;
  }
  request_scene_new();
  const engine::core::FileDialogTicket staleCancel =
      dialog_of(&scene_document_prompt_choose_save);
  if (staleCancel == engine::core::kNoFileDialog) {
    editor_set_world(nullptr);
    return 8;
  }
  scene_document_retire_dialogs();
  editor_set_world(nullptr);

  std::unique_ptr<World> later(new (std::nothrow) World());
  if (later == nullptr) {
    return 9;
  }
  editor_set_world(later.get());
  if (scene_document_prompt_open()) {
    editor_set_world(nullptr);
    return 16; // the first session's prompt outlived it
  }
  const Entity entity = add_named_entity(*later, "Dirty");
  if ((entity == kInvalidEntity) || !push_transform_edit(*later, entity)) {
    editor_set_world(nullptr);
    return 10;
  }
  request_scene_new();
  if (!scene_document_prompt_open()) {
    editor_set_world(nullptr);
    return 11;
  }
  answer(staleCancel, nullptr);
  scene_document_poll_dialog_result();
  if (!scene_document_prompt_open()) {
    editor_set_world(nullptr);
    return 12;
  }
  const engine::core::FileDialogTicket currentCancel =
      dialog_of(&scene_document_prompt_choose_save);
  if (currentCancel == engine::core::kNoFileDialog) {
    editor_set_world(nullptr);
    return 13;
  }
  answer(currentCancel, nullptr);
  scene_document_poll_dialog_result();
  const bool ok =
      !scene_document_prompt_open() && (later->alive_entity_count() != 0U);
  editor_set_world(nullptr);
  return ok ? 0 : 14;
}

/// EXPECTATION (audit #390): a dialog slot is never reused while its
/// dialog may still answer. With every slot held by a retired dialog that
/// has not reported, a new dialog is refused; once one of those dialogs
/// reports, its slot is reclaimed under a new ticket, and repeated
/// retirements keep the pool usable.
int check_request_pool_reclaims_delivered_retired_records() {
  std::unique_ptr<World> world(new (std::nothrow) World());
  if (world == nullptr) {
    return 1;
  }
  editor_set_world(world.get());

  engine::core::FileDialogTicket held[engine::core::kMaxPendingFileDialogs] =
      {};
  for (int i = 0; i < engine::core::kMaxPendingFileDialogs; ++i) {
    held[i] = dialog_of(&request_open_scene_dialog);
    if (held[i] == engine::core::kNoFileDialog) {
      editor_set_world(nullptr);
      return 2;
    }
    for (int j = 0; j < i; ++j) {
      if (held[j] == held[i]) {
        editor_set_world(nullptr);
        return 3;
      }
    }
    scene_document_retire_dialogs();
  }

  if (dialog_of(&request_open_scene_dialog) != engine::core::kNoFileDialog) {
    editor_set_world(nullptr);
    return 4; // every slot is still owned by an unreported dialog
  }

  answer(held[1], nullptr);
  // The answered dialog's slot is free again, under a new ticket: the
  // spent one never names a live request.
  const engine::core::FileDialogTicket reclaimed =
      dialog_of(&request_open_scene_dialog);
  bool reclaimedIsNew = reclaimed != engine::core::kNoFileDialog;
  for (const engine::core::FileDialogTicket ticket : held) {
    reclaimedIsNew = reclaimedIsNew && (reclaimed != ticket);
  }
  if (!reclaimedIsNew) {
    editor_set_world(nullptr);
    return 5;
  }
  scene_document_retire_dialogs();
  scene_document_retire_dialogs();
  if (dialog_of(&request_open_scene_dialog) != engine::core::kNoFileDialog) {
    editor_set_world(nullptr);
    return 6;
  }
  for (int i = 0; i < engine::core::kMaxPendingFileDialogs; ++i) {
    answer(held[i], nullptr);
  }
  const engine::core::FileDialogTicket fresh =
      dialog_of(&request_open_scene_dialog);
  if (fresh == engine::core::kNoFileDialog) {
    editor_set_world(nullptr);
    return 7;
  }
  answer(fresh, nullptr);
  scene_document_poll_dialog_result();
  const bool ok =
      editor_session().document.dialogPendingKind == SceneDialogKind::None;
  editor_set_world(nullptr);
  return ok ? 0 : 8;
}

/// A dialog can return a path longer than the document holds -- a Linux
/// path runs to 4096 bytes, the document's to 512. The document's path is
/// what Save As writes to, so a cut path names a different file: the
/// result must be refused, not truncated, and the dialog released as if
/// cancelled so nothing waits on it.
int check_overlong_dialog_path_is_refused_not_truncated() {
  std::unique_ptr<World> world(new (std::nothrow) World());
  if (world == nullptr) {
    return 1;
  }
  editor_set_world(world.get());

  const engine::core::FileDialogTicket armed =
      dialog_of(&request_save_scene_as);
  if (armed == engine::core::kNoFileDialog) {
    editor_set_world(nullptr);
    return 2;
  }

  // One byte past what the record can hold with its terminator.
  static char longPath[kMaxDocumentPathLength + 1U] = {};
  std::memset(longPath, 'a', kMaxDocumentPathLength);
  longPath[0] = '/';
  longPath[kMaxDocumentPathLength] = '\0';
  answer(armed, longPath);

  scene_document_poll_dialog_result();
  const SceneDocumentState &doc = editor_session().document;
  const bool released = doc.dialogPendingKind == SceneDialogKind::None;
  const bool untouched = !doc.hasPath;
  editor_set_world(nullptr);
  if (!released) {
    return 4;
  }
  return untouched ? 0 : 5;
}

} // namespace

/// Runs this executable or test program.
int main() {
  struct NamedCheck {
    const char *name;
    int (*fn)();
  };
  const NamedCheck checks[] = {
      {"check_clean_document_actions_run_immediately",
       &check_clean_document_actions_run_immediately},
      {"check_dirty_new_arms_prompt_and_cancel_restores",
       &check_dirty_new_arms_prompt_and_cancel_restores},
      {"check_dirty_new_discard_performs_new",
       &check_dirty_new_discard_performs_new},
      {"check_dirty_open_save_continues_with_titled_document",
       &check_dirty_open_save_continues_with_titled_document},
      {"check_dirty_new_save_as_continuation_via_simulated_dialog",
       &check_dirty_new_save_as_continuation_via_simulated_dialog},
      {"check_save_failure_keeps_prompt_armed",
       &check_save_failure_keeps_prompt_armed},
      {"check_quit_gate_defers_while_dirty",
       &check_quit_gate_defers_while_dirty},
      {"check_project_switch_gate_defers_while_dirty",
       &check_project_switch_gate_defers_while_dirty},
      {"check_retired_dialog_result_is_discarded",
       &check_retired_dialog_result_is_discarded},
      {"check_fresh_dialog_after_retire_completes",
       &check_fresh_dialog_after_retire_completes},
      {"check_request_pool_reclaims_delivered_retired_records",
       &check_request_pool_reclaims_delivered_retired_records},
      {"check_overlong_dialog_path_is_refused_not_truncated",
       &check_overlong_dialog_path_is_refused_not_truncated},
  };

  // Saves and opens below add to the recent-scenes list; the guard keeps
  // that out of the developer's real save directory.
  engine::tests::RecentScenesGuard recentGuard;
  if (!ensure_scratch_root() ||
      !recentGuard.arm("editor_scene_document_prompt_user")) {
    std::fprintf(stderr, "editor_scene_document_prompt_test: the "
                         "recent-scenes guard could not be armed\n");
    return 98;
  }

  for (const auto &check : checks) {
    const int result = check.fn();
    if (result != 0) {
      std::fprintf(stderr, "editor_scene_document_prompt_test: %s failed: %d\n",
                   check.name, result);
      static_cast<void>(recentGuard.disarm());
      return result;
    }
  }

  if (!recentGuard.disarm()) {
    return 99;
  }
  std::printf("editor_scene_document_prompt_test: all tests passed\n");
  return 0;
}
