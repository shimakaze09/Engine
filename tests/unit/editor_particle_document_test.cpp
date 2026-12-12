// Verifies the Particle System Editor as a document of its own, through
// the functions its panel calls:
// - opening a .particles file loads it clean; one changed gesture is one
//   undo step, dirtying the document, and undo and redo move the buffer
//   and its dirtiness across the saved position;
// - Save writes a file that loads back as the buffer, and refuses an
//   asset out of range, leaving the file as it was;
// - a file changed on disk since it was read refuses Save until
//   Overwrite;
// - switching to another asset or closing while dirty waits behind the
//   prompt, where Cancel keeps the edits, Discard reverts them from the
//   file and Save writes them, each then carrying out the action;
// - the quit gate covers an unsaved Particle System, and the quit
//   prompt's Save writes it;
// - undo and redo route to the panel while it is the undo target;
// - the preview simulates the buffer and starts over when an edit changes
//   it.

#include "editor_asset_documents.h"
#include "editor_history.h"
#include "editor_particle_edit.h"
#include "editor_scene_document.h"
#include "editor_session.h"
#include "engine/core/vfs.h"
#include "engine/editor/editor.h"
#include "engine/runtime/particle_system.h"
#include "engine/runtime/world.h"

#include <cstdio>
#include <cstring>
#include <filesystem>
#include <memory>
#include <new>
#include <system_error>

namespace {

using namespace engine::editor;
namespace rt = engine::runtime;

constexpr const char *kMountPrefix = "edparticles";
constexpr const char *kOsPathA = "editor_particle_document_a.particles";
constexpr const char *kOsPathB = "editor_particle_document_b.particles";
constexpr const char *kVirtualPathA =
    "edparticles/editor_particle_document_a.particles";
constexpr const char *kVirtualPathB =
    "edparticles/editor_particle_document_b.particles";
/// A burst of eight at the start of each one-second cycle.
constexpr const char *kSystemA =
    "{\"version\": 1, \"rate\": 0, \"duration\": 1, \"looping\": true, "
    "\"bursts\": [{\"time\": 0, \"count\": 8}], \"lifetime\": [5, 5]}";
constexpr const char *kSystemB = "{\"version\": 1, \"rate\": 4}";

bool write_file(const char *path, const char *text) noexcept {
  FILE *file = nullptr;
#ifdef _WIN32
  if (fopen_s(&file, path, "wb") != 0) {
    file = nullptr;
  }
#else
  file = std::fopen(path, "wb");
#endif
  if (file == nullptr) {
    return false;
  }
  const std::size_t size = std::strlen(text);
  const std::size_t written = std::fwrite(text, 1U, size, file);
  std::fclose(file);
  return written == size;
}

/// The rate the file on disk holds, or -1 when it will not load.
float rate_on_disk(const char *virtualPath) noexcept {
  rt::ParticleSystemDesc desc{};
  return rt::load_particle_system(virtualPath, &desc) ? desc.rate : -1.0F;
}

ParticleEditorState &state() noexcept {
  return editor_session().particleEditor;
}

/// One gesture that changes the rate and ends at once.
void edit_rate(float rate) noexcept {
  const rt::ParticleSystemDesc before = state().buffer;
  state().buffer.rate = rate;
  particle_editor_apply_frame(state(), before, true, false);
}

/// Fresh files and an empty editor per check, torn down after.
struct Scope final {
  std::unique_ptr<rt::World> world{new (std::nothrow) rt::World()};

  Scope() noexcept {
    static_cast<void>(write_file(kOsPathA, kSystemA));
    static_cast<void>(write_file(kOsPathB, kSystemB));
    editor_set_world(world.get());
  }
  ~Scope() noexcept {
    scene_document_prompt_choose_cancel();
    reset_particle_editor(state());
    editor_session().commandHistory.clear();
    editor_set_world(nullptr);
    std::error_code ec{};
    std::filesystem::remove(kOsPathA, ec);
    std::filesystem::remove(kOsPathB, ec);
  }
  Scope(const Scope &) = delete;
  Scope &operator=(const Scope &) = delete;
};

int check_edit_undo_and_save() noexcept {
  Scope scope;
  open_particle_editor(state(), kVirtualPathA);
  if (!state().open || !state().found || particle_editor_is_dirty(state()) ||
      (state().buffer.bursts[0].count != 8U)) {
    return 1;
  }
  edit_rate(12.0F);
  if (!particle_editor_is_dirty(state()) || !state().history.can_undo()) {
    return 2;
  }
  // An edit that ends where it began records nothing.
  const rt::ParticleSystemDesc unchanged = state().buffer;
  particle_editor_apply_frame(state(), unchanged, true, false);
  state().history.undo();
  if (particle_editor_is_dirty(state()) || (state().buffer.rate != 0.0F)) {
    return 3;
  }
  state().history.redo();
  if (!particle_editor_is_dirty(state()) || (state().buffer.rate != 12.0F)) {
    return 4;
  }
  if (!save_particle_editor(state(), false) ||
      particle_editor_is_dirty(state()) ||
      (rate_on_disk(kVirtualPathA) != 12.0F)) {
    return 5;
  }
  // Undo past the save re-dirties.
  state().history.undo();
  if (!particle_editor_is_dirty(state())) {
    return 6;
  }
  return 0;
}

int check_invalid_asset_is_not_written() noexcept {
  Scope scope;
  open_particle_editor(state(), kVirtualPathA);
  edit_rate(-5.0F);
  if (save_particle_editor(state(), false) ||
      (state().lastSaveError[0] == '\0') ||
      (rate_on_disk(kVirtualPathA) != 0.0F)) {
    return 10;
  }
  return 0;
}

int check_disk_conflict() noexcept {
  Scope scope;
  open_particle_editor(state(), kVirtualPathA);
  edit_rate(3.0F);
  if (!write_file(kOsPathA, kSystemB) || save_particle_editor(state(), false) ||
      !state().diskConflict || (rate_on_disk(kVirtualPathA) != 4.0F)) {
    return 20;
  }
  if (!save_particle_editor(state(), true) ||
      (rate_on_disk(kVirtualPathA) != 3.0F) || state().diskConflict) {
    return 21;
  }
  return 0;
}

int check_switching_and_closing_are_gated() noexcept {
  Scope scope;
  open_particle_editor(state(), kVirtualPathA);
  edit_rate(7.0F);
  open_particle_editor(state(), kVirtualPathB);
  if (!state().unsavedPromptOpen ||
      (std::strcmp(state().virtualPath, kVirtualPathA) != 0)) {
    return 30;
  }
  particle_editor_prompt_choose_cancel(state());
  if (state().unsavedPromptOpen || !particle_editor_is_dirty(state()) ||
      (state().buffer.rate != 7.0F)) {
    return 31;
  }
  open_particle_editor(state(), kVirtualPathB);
  particle_editor_prompt_choose_discard(state());
  if (state().unsavedPromptOpen ||
      (std::strcmp(state().virtualPath, kVirtualPathB) != 0) ||
      (state().buffer.rate != 4.0F) || (rate_on_disk(kVirtualPathA) != 0.0F)) {
    return 32;
  }
  edit_rate(9.0F);
  request_close_particle_editor(state());
  if (!state().open || !state().unsavedPromptOpen) {
    return 33;
  }
  particle_editor_prompt_choose_save(state());
  if (state().open || (rate_on_disk(kVirtualPathB) != 9.0F)) {
    return 34;
  }
  return 0;
}

int check_quit_gate_covers_particles() noexcept {
  Scope scope;
  open_particle_editor(state(), kVirtualPathA);
  edit_rate(5.0F);
  if (!any_asset_document_dirty() || request_scene_quit() ||
      !scene_document_prompt_covers_assets()) {
    return 40;
  }
  scene_document_prompt_choose_save();
  if (particle_editor_is_dirty(state()) ||
      (rate_on_disk(kVirtualPathA) != 5.0F)) {
    return 41;
  }
  return 0;
}

int check_undo_routes_to_the_panel() noexcept {
  Scope scope;
  open_particle_editor(state(), kVirtualPathA);
  edit_rate(6.0F);
  state().undoTarget = true;
  if (!editor_history_can_undo()) {
    return 50;
  }
  editor_history_undo();
  if (state().buffer.rate != 0.0F) {
    return 51;
  }
  editor_history_redo();
  state().undoTarget = false;
  if (state().buffer.rate != 6.0F) {
    return 52;
  }
  return 0;
}

int check_preview() noexcept {
  Scope scope;
  open_particle_editor(state(), kVirtualPathA);
  // A step's worth of wall time fires the opening burst.
  particle_editor_advance_preview(state(), 1.0F / 30.0F);
  if (state().preview.pool.alive_count() != 8U) {
    return 60;
  }
  // An edit starts the preview over: the next frame's burst is the new one.
  const rt::ParticleSystemDesc before = state().buffer;
  state().buffer.bursts[0].count = 3U;
  particle_editor_apply_frame(state(), before, true, false);
  particle_editor_advance_preview(state(), 1.0F / 30.0F);
  if (state().preview.pool.alive_count() != 3U) {
    return 61;
  }
  state().preview.playing = false;
  particle_editor_advance_preview(state(), 2.0F);
  if (state().preview.pool.alive_count() != 3U) {
    return 62;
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
      {"check_invalid_asset_is_not_written",
       &check_invalid_asset_is_not_written},
      {"check_disk_conflict", &check_disk_conflict},
      {"check_switching_and_closing_are_gated",
       &check_switching_and_closing_are_gated},
      {"check_quit_gate_covers_particles", &check_quit_gate_covers_particles},
      {"check_undo_routes_to_the_panel", &check_undo_routes_to_the_panel},
      {"check_preview", &check_preview},
  };
  int result = 0;
  for (const NamedCheck &check : checks) {
    result = check.fn();
    if (result != 0) {
      std::fprintf(stderr, "editor_particle_document_test: %s failed: %d\n",
                   check.name, result);
      break;
    }
  }
  engine::core::shutdown_vfs();
  if (result == 0) {
    std::printf("editor_particle_document_test: all checks passed\n");
  }
  return result;
}
