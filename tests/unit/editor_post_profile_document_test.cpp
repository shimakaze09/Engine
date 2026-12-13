// Verifies the Post Profile Editor as a document of its own, through the
// functions its panel calls:
// - opening a .postprofile file loads it clean; one changed gesture is one
//   undo step, dirtying the document, and undo and redo move the buffer
//   and its dirtiness across the saved position;
// - Save writes a file that loads back as the buffer, carrying the members
//   this build does not read, and refuses a profile out of range, leaving
//   the file as it was;
// - a file changed on disk since it was read refuses Save until
//   Overwrite;
// - closing while dirty waits behind the prompt, whose Save writes it;
// - the quit gate covers an unsaved Post Profile;
// - undo routes to the panel while it is the undo target;
// - the clamp brings every value a field lets through into range;
// - an Assets-panel open of a Post Profile opens it in this editor.

#include "editor_asset_documents.h"
#include "editor_asset_index.h"
#include "editor_commands.h"
#include "editor_history.h"
#include "editor_post_profile_edit.h"
#include "editor_scene_document.h"
#include "editor_session.h"
#include "engine/core/vfs.h"
#include "engine/editor/editor.h"
#include "engine/runtime/post_profile.h"
#include "engine/runtime/world.h"

#include <cmath>
#include <cstdio>
#include <cstring>
#include <filesystem>
#include <fstream>
#include <iterator>
#include <limits>
#include <memory>
#include <new>
#include <string>
#include <system_error>

namespace {

using namespace engine::editor;
namespace rt = engine::runtime;

constexpr const char *kMountPrefix = "edpost";
constexpr const char *kOsPath = "editor_post_profile_document.postprofile";
constexpr const char *kVirtualPath =
    "edpost/editor_post_profile_document.postprofile";
constexpr const char *kProfile =
    "{\"version\": 1, \"exposure\": 2, \"vignette\": [1, 2]}";

bool write_file(const char *path, const char *text) noexcept {
  std::ofstream file(path, std::ios::binary | std::ios::trunc);
  file << text;
  file.close();
  return !file.fail();
}

/// The exposure the file on disk holds, or -1 when it will not load.
float exposure_on_disk() noexcept {
  rt::PostProfile profile{};
  return rt::load_post_profile(kVirtualPath, &profile) ? profile.exposure
                                                       : -1.0F;
}

std::string text_on_disk() {
  std::ifstream file(kOsPath, std::ios::binary);
  return std::string((std::istreambuf_iterator<char>(file)),
                     std::istreambuf_iterator<char>());
}

PostProfileEditorState &state() noexcept {
  return editor_session().postProfileEditor;
}

/// One gesture that changes the exposure and ends at once.
void edit_exposure(float exposure) noexcept {
  const rt::PostProfile before = state().buffer;
  state().buffer.exposure = exposure;
  value_document_apply_frame(state(), before, true, false);
}

/// A fresh file and an empty editor per check, torn down after.
struct Scope final {
  std::unique_ptr<rt::World> world{new (std::nothrow) rt::World()};

  Scope() noexcept {
    static_cast<void>(write_file(kOsPath, kProfile));
    editor_set_world(world.get());
  }
  ~Scope() noexcept {
    scene_document_prompt_choose_cancel();
    reset_value_document(state());
    editor_session().commandHistory.clear();
    editor_set_world(nullptr);
    std::error_code ec{};
    std::filesystem::remove(kOsPath, ec);
  }
  Scope(const Scope &) = delete;
  Scope &operator=(const Scope &) = delete;
};

int check_edit_undo_and_save() noexcept {
  Scope scope;
  open_value_document(state(), kVirtualPath);
  if (!state().open || !state().found || value_document_is_dirty(state()) ||
      (state().buffer.exposure != 2.0F)) {
    return 1;
  }
  edit_exposure(0.5F);
  if (!value_document_is_dirty(state()) || !state().history.can_undo()) {
    return 2;
  }
  // An edit that ends where it began records nothing.
  const rt::PostProfile unchanged = state().buffer;
  value_document_apply_frame(state(), unchanged, true, false);
  state().history.undo();
  if (value_document_is_dirty(state()) || (state().buffer.exposure != 2.0F)) {
    return 3;
  }
  state().history.redo();
  if (!save_value_document(state(), false) ||
      value_document_is_dirty(state()) || (exposure_on_disk() != 0.5F) ||
      (text_on_disk().find("vignette") == std::string::npos)) {
    return 4;
  }
  state().history.undo();
  return value_document_is_dirty(state()) ? 0 : 5;
}

int check_invalid_profile_is_not_written() noexcept {
  Scope scope;
  open_value_document(state(), kVirtualPath);
  const rt::PostProfile before = state().buffer;
  state().buffer.gradingStrength = 3.0F;
  value_document_apply_frame(state(), before, true, false);
  if (save_value_document(state(), false) ||
      (state().lastSaveError[0] == '\0') || (exposure_on_disk() != 2.0F)) {
    return 10;
  }
  return 0;
}

int check_disk_conflict() noexcept {
  Scope scope;
  open_value_document(state(), kVirtualPath);
  edit_exposure(4.0F);
  if (!write_file(kOsPath, "{\"version\": 1, \"exposure\": 8}") ||
      save_value_document(state(), false) || !state().diskConflict ||
      (exposure_on_disk() != 8.0F)) {
    return 20;
  }
  if (!save_value_document(state(), true) || (exposure_on_disk() != 4.0F) ||
      state().diskConflict) {
    return 21;
  }
  return 0;
}

int check_close_and_quit_are_gated() noexcept {
  Scope scope;
  open_value_document(state(), kVirtualPath);
  edit_exposure(3.0F);
  request_close_value_document(state());
  if (!state().open || !state().unsavedPromptOpen) {
    return 30;
  }
  value_document_prompt_cancel(state());
  if (state().unsavedPromptOpen || !value_document_is_dirty(state())) {
    return 31;
  }
  if (!any_asset_document_dirty() || request_scene_quit() ||
      !scene_document_prompt_covers_assets()) {
    return 32;
  }
  scene_document_prompt_choose_save();
  if (value_document_is_dirty(state()) || (exposure_on_disk() != 3.0F)) {
    return 33;
  }
  edit_exposure(6.0F);
  request_close_value_document(state());
  value_document_prompt_save(state());
  if (state().open || (exposure_on_disk() != 6.0F)) {
    return 34;
  }
  return 0;
}

int check_undo_routes_to_the_panel() noexcept {
  Scope scope;
  open_value_document(state(), kVirtualPath);
  edit_exposure(5.0F);
  state().undoTarget = true;
  if (!editor_history_can_undo()) {
    return 40;
  }
  editor_history_undo();
  const bool undone = state().buffer.exposure == 2.0F;
  state().undoTarget = false;
  return undone ? 0 : 41;
}

int check_clamp() noexcept {
  rt::PostProfile profile{};
  profile.tonemap = static_cast<engine::renderer::TonemapOperator>(7);
  profile.exposure = 0.0F;
  profile.gradingStrength = -1.0F;
  clamp_post_profile(&profile);
  if ((profile.tonemap != engine::renderer::TonemapOperator::Aces) ||
      (profile.exposure != rt::kMinPostExposure) ||
      (profile.gradingStrength != 0.0F) || !rt::post_profile_is_valid(profile)) {
    return 50;
  }
  profile.exposure = std::numeric_limits<float>::infinity();
  profile.gradingStrength = std::numeric_limits<float>::quiet_NaN();
  clamp_post_profile(&profile);
  if ((profile.exposure != 1.0F) || (profile.gradingStrength != 1.0F)) {
    return 51;
  }
  profile.exposure = 1.0e9F;
  profile.depthOfField.fStop = 0.1F;
  profile.depthOfField.focusDistance = -3.0F;
  profile.motionBlur.shutter = 4.0F;
  profile.motionBlur.maxBlur = -1.0F;
  clamp_post_profile(&profile);
  return ((profile.exposure == rt::kMaxPostExposure) &&
          rt::post_profile_is_valid(profile))
             ? 0
             : 52;
}

int check_assets_panel_opens_it() noexcept {
  Scope scope;
  AssetIndexEntry entry{};
  entry.kind = engine::content::AssetTypeTag::PostProfile;
  std::snprintf(entry.virtualPath, sizeof(entry.virtualPath), "%s",
                kVirtualPath);
  if ((resolve_asset_open_action(entry.kind) !=
       AssetOpenAction::EditInPlace) ||
      !execute_asset_open(entry) || !state().open ||
      (std::strcmp(state().virtualPath, kVirtualPath) != 0)) {
    return 60;
  }
  return 0;
}

} // namespace

int main() {
  if (!engine::core::initialize_vfs()) {
    return 1;
  }
  if (!engine::core::mount(kMountPrefix, ".")) {
    engine::core::shutdown_vfs();
    return 2;
  }
  struct NamedCheck {
    const char *name;
    int (*fn)() noexcept;
  };
  const NamedCheck checks[] = {
      {"check_edit_undo_and_save", &check_edit_undo_and_save},
      {"check_invalid_profile_is_not_written",
       &check_invalid_profile_is_not_written},
      {"check_disk_conflict", &check_disk_conflict},
      {"check_close_and_quit_are_gated", &check_close_and_quit_are_gated},
      {"check_undo_routes_to_the_panel", &check_undo_routes_to_the_panel},
      {"check_clamp", &check_clamp},
      {"check_assets_panel_opens_it", &check_assets_panel_opens_it},
  };
  int result = 0;
  for (const NamedCheck &check : checks) {
    result = check.fn();
    if (result != 0) {
      std::fprintf(stderr,
                   "editor_post_profile_document_test: %s failed: %d\n",
                   check.name, result);
      break;
    }
  }
  engine::core::shutdown_vfs();
  if (result == 0) {
    std::printf("editor_post_profile_document_test: all checks passed\n");
  }
  return result;
}
