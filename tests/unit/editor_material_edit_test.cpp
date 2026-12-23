// Verifies the material editor's business logic (issue #160): opening
// loads the resolved state, a field-edit gesture applies live immediately
// and pushes exactly one undo step (onto the material document's own
// history) once the gesture ends, undo/redo round trips through the live
// database record, Save persists to disk, Reload takes the file's values
// over unsaved edits, which Undo brings back, the ungated close primitive
// does not discard already-applied live edits, undo on a child hands a
// field back to its parent, an undo or redo shows in the panel's fields,
// and the material's own parameter values, and the authored program it
// names, edit, undo and save the same way.

#include "editor_commands.h"
#include "editor_material_edit.h"
#include "editor_session.h"
#include "engine/content/asset_catalog.h"
#include "engine/core/vfs.h"
#include "engine/editor/editor.h"
#include "engine/renderer/asset_database.h"
#include "engine/renderer/material_inheritance.h"
#include "engine/renderer/material_parameter_values.h"
#include "engine/runtime/editor_asset_service.h"
#include "engine/runtime/editor_bridge.h"
#include "engine/runtime/service_registry.h"
#include "engine/runtime/world.h"

#include "../material_ref_fixture.h"

#include <cstdio>
#include <cstring>
#include <memory>
#include <new>

namespace {

using namespace engine::editor;

constexpr const char *kMountPrefix = "edmatpanel";
constexpr const char *kOsPath = "editor_material_edit_test.json";
constexpr const char *kVirtualPath =
    "edmatpanel/editor_material_edit_test.json";

bool exactly_equal(float lhs, float rhs) noexcept { return lhs == rhs; }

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

void remove_file(const char *path) noexcept {
  static_cast<void>(std::remove(path));
}

/// Reads a whole small file into `out`; false when it cannot.
bool read_file(const char *path, char *out, std::size_t capacity) noexcept {
  FILE *file = nullptr;
#ifdef _WIN32
  if (fopen_s(&file, path, "rb") != 0) {
    file = nullptr;
  }
#else
  file = std::fopen(path, "rb");
#endif
  if (file == nullptr) {
    return false;
  }
  const std::size_t read = std::fread(out, 1U, capacity - 1U, file);
  std::fclose(file);
  out[read] = '\0';
  return read > 0U;
}

/// Binds a fresh asset database as the published editor asset service, and
/// resets the material editor + command history on destruction so tests
/// never leak process-wide state into each other.
struct MaterialEditScope final {
  std::unique_ptr<engine::renderer::AssetDatabase> database;
  engine::runtime::EngineAssetDatabaseService service{};
  std::unique_ptr<engine::content::AssetCatalog> serviceCatalog{
      new (std::nothrow) engine::content::AssetCatalog()};

  MaterialEditScope() noexcept
      : database(new(std::nothrow) engine::renderer::AssetDatabase()) {
    service.database = database.get();
    service.catalog = serviceCatalog.get();
    engine::runtime::set_editor_asset_service(&service);
  }

  ~MaterialEditScope() noexcept {
    close_material_editor();
    editor_session().commandHistory.clear();
    engine::runtime::set_editor_asset_service(nullptr);
  }

  bool valid() const noexcept { return database != nullptr; }
};

/// EXPECTATION: opening a material loads its resolved state into the
/// panel buffer.
int check_open_loads_state() noexcept {
  if (!write_file(kOsPath, "{\"version\":4,\"roughness\":0.3}")) {
    return 1;
  }
  MaterialEditScope scope;
  const auto finish = [&](int result) noexcept {
    remove_file(kOsPath);
    return result;
  };
  if (!scope.valid()) {
    return finish(2);
  }

  open_material_editor(kVirtualPath);
  const MaterialEditorState &state = material_editor_state();
  if (!state.open || !state.found ||
      !exactly_equal(state.buffer.roughness, 0.3F)) {
    return finish(3);
  }

  return finish(0);
}

/// EXPECTATION: a live edit applies to the database record immediately
/// (visible through editor_load_material without a save), and ending the
/// gesture pushes exactly one undoable command whose undo restores the
/// prior value.
int check_live_edit_and_undo() noexcept {
  if (!write_file(kOsPath, "{\"version\":4,\"roughness\":0.3,"
                           "\"metallic\":0.1}")) {
    return 10;
  }
  MaterialEditScope scope;
  const auto finish = [&](int result) noexcept {
    remove_file(kOsPath);
    return result;
  };
  if (!scope.valid()) {
    return finish(11);
  }

  open_material_editor(kVirtualPath);
  MaterialEditorState &state = material_editor_state();
  if (!state.found) {
    return finish(12);
  }

  // Simulate one drag gesture spanning three frames: item active while
  // dragging, released on the third.
  const engine::renderer::Material beforeGesture = state.buffer;
  const engine::renderer::MaterialTextureSlots beforeSlots = state.textureSlots;

  state.buffer.roughness = 0.5F;
  material_editor_apply_frame(beforeGesture, beforeSlots, true, true);
  // Live value must already be visible without ending the gesture.
  if (!exactly_equal(
          engine::runtime::editor_load_material(kVirtualPath).params.roughness,
          0.5F)) {
    return finish(13);
  }

  state.buffer.roughness = 0.9F;
  material_editor_apply_frame(beforeGesture, beforeSlots, true, true);

  // Gesture ends: item no longer active.
  material_editor_apply_frame(beforeGesture, beforeSlots, false, false);
  if (!exactly_equal(state.buffer.roughness, 0.9F)) {
    return finish(14);
  }
  if (!material_editor_history().can_undo() ||
      editor_session().commandHistory.can_undo()) {
    return finish(15); // exactly one command, on the material's own stack
  }

  if (!material_editor_history().undo()) {
    return finish(16);
  }
  if (!exactly_equal(
          engine::runtime::editor_load_material(kVirtualPath).params.roughness,
          0.3F)) {
    return finish(17); // undo restored the pre-gesture value
  }

  if (!material_editor_history().redo()) {
    return finish(18);
  }
  if (!exactly_equal(
          engine::runtime::editor_load_material(kVirtualPath).params.roughness,
          0.9F)) {
    return finish(19); // redo re-applied the gesture's final value
  }

  return finish(0);
}

/// EXPECTATION (#1447): an undo shows in the panel's fields, so the next
/// edit, which writes the whole buffer back, keeps the undone value.
int check_undo_shows_in_panel() noexcept {
  if (!write_file(kOsPath, "{\"version\":4,\"roughness\":0.3,"
                           "\"metallic\":0.1}")) {
    return 300;
  }
  MaterialEditScope scope;
  const auto finish = [&](int result) noexcept {
    remove_file(kOsPath);
    return result;
  };
  if (!scope.valid()) {
    return finish(301);
  }
  open_material_editor(kVirtualPath);
  MaterialEditorState &state = material_editor_state();
  if (!state.found) {
    return finish(302);
  }
  const engine::renderer::Material before = state.buffer;
  const engine::renderer::MaterialTextureSlots beforeSlots = state.textureSlots;
  state.buffer.roughness = 0.9F;
  material_editor_apply_frame(before, beforeSlots, true, false);
  if (!material_editor_history().undo() ||
      !exactly_equal(state.buffer.roughness, 0.3F)) {
    return finish(303); // the panel kept the undone value
  }
  if (!material_editor_history().redo() ||
      !exactly_equal(state.buffer.roughness, 0.9F)) {
    return finish(304); // the panel missed the redo
  }
  if (!material_editor_history().undo()) {
    return finish(305);
  }
  const engine::renderer::Material afterUndo = state.buffer;
  state.buffer.metallic = 0.6F;
  material_editor_apply_frame(afterUndo, beforeSlots, true, false);
  const engine::runtime::EditorMaterialState live =
      engine::runtime::editor_load_material(kVirtualPath);
  if (!exactly_equal(live.params.roughness, 0.3F) ||
      !exactly_equal(live.params.metallic, 0.6F)) {
    return finish(306); // the next edit brought the undone value back
  }
  return finish(0);
}

/// EXPECTATION: Save persists the live buffer to disk; Reload discards an
/// unsaved edit and reflects whatever is on disk (or leaves the buffer
/// untouched on a malformed file).
int check_save_and_reload() noexcept {
  if (!write_file(kOsPath, "{\"version\":4,\"roughness\":0.2}")) {
    return 20;
  }
  MaterialEditScope scope;
  const auto finish = [&](int result) noexcept {
    remove_file(kOsPath);
    return result;
  };
  if (!scope.valid()) {
    return finish(21);
  }

  open_material_editor(kVirtualPath);
  MaterialEditorState &state = material_editor_state();
  if (!state.found) {
    return finish(22);
  }

  const engine::renderer::Material before = state.buffer;
  const engine::renderer::MaterialTextureSlots beforeSlots = state.textureSlots;
  state.buffer.roughness = 0.77F;
  material_editor_apply_frame(before, beforeSlots, true,
                              false); // ends immediately

  if (!save_material_editor() || material_editor_is_dirty()) {
    return finish(23);
  }

  // A further unsaved edit...
  const engine::renderer::Material beforeSecond = state.buffer;
  const engine::renderer::MaterialTextureSlots beforeSecondSlots =
      state.textureSlots;
  state.buffer.roughness = 0.11F;
  material_editor_apply_frame(beforeSecond, beforeSecondSlots, true, false);
  if (!exactly_equal(state.buffer.roughness, 0.11F) ||
      !material_editor_is_dirty()) {
    return finish(24);
  }

  // ...Reload discards it and reflects the saved (0.77) value.
  if (!reload_material_editor_from_disk()) {
    return finish(25);
  }
  if (!exactly_equal(state.buffer.roughness, 0.77F) ||
      material_editor_is_dirty()) {
    return finish(26);
  }
  // Undo brings the edit it replaced back, still unsaved (#1634).
  if (!material_editor_history().undo() ||
      !exactly_equal(state.buffer.roughness, 0.11F) ||
      !material_editor_is_dirty()) {
    return finish(27);
  }

  return finish(0);
}

/// EXPECTATION: the ungated close primitive does not revert an
/// already-applied live edit (only the panel's own visibility changes);
/// the gated request_close_material_editor path is covered by
/// engine_unit_editor_material_document.
int check_close_keeps_live_edit() noexcept {
  if (!write_file(kOsPath, "{\"version\":4,\"roughness\":0.4}")) {
    return 30;
  }
  MaterialEditScope scope;
  const auto finish = [&](int result) noexcept {
    remove_file(kOsPath);
    return result;
  };
  if (!scope.valid()) {
    return finish(31);
  }

  open_material_editor(kVirtualPath);
  MaterialEditorState &state = material_editor_state();
  const engine::renderer::Material before = state.buffer;
  const engine::renderer::MaterialTextureSlots beforeSlots = state.textureSlots;
  state.buffer.roughness = 0.66F;
  material_editor_apply_frame(before, beforeSlots, true, false);

  close_material_editor();
  if (material_editor_state().open) {
    return finish(32);
  }
  if (!exactly_equal(
          engine::runtime::editor_load_material(kVirtualPath).params.roughness,
          0.66F)) {
    return finish(33);
  }

  return finish(0);
}

/// EXPECTATION: undoing an edit on a child hands the field back to its
/// parent (#543). An edit makes a field one the child overrides; an undo
/// that restored only the value left the field overridden, so saving
/// pinned a value the author had reverted and the parent's later edits
/// never reached it.
int check_undo_returns_field_to_parent() noexcept {
  constexpr const char *kParentOs = "editor_material_edit_parent.json";
  constexpr const char *kChildOs = "editor_material_edit_child.json";
  constexpr const char *kChildVirtual =
      "edmatpanel/editor_material_edit_child.json";
  MaterialEditScope scope;
  const auto finish = [&](int result) noexcept {
    remove_file(kParentOs);
    remove_file(kChildOs);
    return result;
  };
  if (!scope.valid()) {
    return finish(61);
  }
  char childJson[160] = {};
  std::snprintf(
      childJson, sizeof(childJson),
      "{\"version\":4,\"parent\":\"%s\",\"roughness\":0.7}",
      engine::tests::catalog_material(
          scope.service.catalog, "edmatpanel/editor_material_edit_parent.json")
          .text);
  if (!write_file(kParentOs, "{\"version\":4,\"roughness\":0.3,"
                             "\"metallic\":0.1}") ||
      !write_file(kChildOs, childJson)) {
    return finish(60);
  }

  open_material_editor(kChildVirtual);
  MaterialEditorState &state = material_editor_state();
  if (!state.found || !state.hasParent) {
    return finish(62);
  }
  const engine::renderer::Material beforeGesture = state.buffer;
  const engine::renderer::MaterialTextureSlots beforeSlots = state.textureSlots;
  state.buffer.metallic = 0.9F;
  material_editor_apply_frame(beforeGesture, beforeSlots, true, true);
  material_editor_apply_frame(beforeGesture, beforeSlots, false, false);
  if (!material_editor_history().undo()) {
    return finish(63);
  }
  if (!save_material_editor()) {
    return finish(64);
  }

  char text[512] = {};
  if (!read_file(kChildOs, text, sizeof(text))) {
    return finish(65);
  }
  if ((std::strstr(text, "\"metallic\"") != nullptr) ||
      (std::strstr(text, "\"roughness\"") == nullptr)) {
    std::printf("child saved after undo: %s\n", text);
    return finish(66);
  }

  // Redo makes it an override again.
  if (!material_editor_history().redo() || !save_material_editor()) {
    return finish(67);
  }
  if (!read_file(kChildOs, text, sizeof(text))) {
    return finish(68);
  }
  if (std::strstr(text, "\"metallic\"") == nullptr) {
    std::printf("child saved after redo: %s\n", text);
    return finish(69);
  }
  return finish(0);
}

} // namespace

/// EXPECTATION (#168 M5): a world rebind is a full session transition — an
/// open material editor with an in-progress gesture is discarded wholesale
/// (panel closed, asset id dropped, gesture abandoned without finalizing),
/// unlike user-driven close, which finalizes and is covered above.
int check_world_clear_resets_editor() noexcept {
  if (!write_file(kOsPath, "{\"version\":4,\"roughness\":0.3}")) {
    return 40;
  }
  MaterialEditScope scope;
  const auto finish = [&](int result) noexcept {
    editor_set_world(nullptr);
    remove_file(kOsPath);
    return result;
  };
  if (!scope.valid()) {
    return finish(41);
  }

  std::unique_ptr<engine::runtime::World> world(new (std::nothrow)
                                                    engine::runtime::World());
  if (world == nullptr) {
    return finish(42);
  }
  editor_set_world(world.get());

  open_material_editor(kVirtualPath);
  MaterialEditorState &state = material_editor_state();
  if (!state.open || !state.found) {
    return finish(43);
  }

  // Leave a gesture in flight so the reset path (not close's finalize) is
  // what must handle it.
  const engine::renderer::Material beforeParams = state.buffer;
  const engine::renderer::MaterialTextureSlots beforeSlots = state.textureSlots;
  state.buffer.roughness = 0.7F;
  material_editor_apply_frame(beforeParams, beforeSlots, true, true);
  if (!state.gestureActive) {
    return finish(44);
  }

  // The pipeline-teardown path: the bridge rebinds the world to null.
  editor_set_world(nullptr);

  if (state.open || state.gestureActive || material_editor_is_dirty()) {
    return finish(45);
  }
  if (state.materialId != engine::content::kInvalidAssetId) {
    return finish(46);
  }
  if (editor_session().commandHistory.can_undo() ||
      material_editor_history().can_undo()) {
    return finish(47);
  }

  return finish(0);
}

// Moves one field of any type the material tables list to a different
// value, so the table-driven check below needs no per-field code.
void perturb(float *value) noexcept { *value += 0.25F; }
void perturb(engine::math::Vec3 *value) noexcept { value->x += 0.25F; }
void perturb(engine::math::Vec2 *value) noexcept { value->x += 0.25F; }
void perturb(engine::renderer::ShadingModel *value) noexcept {
  *value = (*value == engine::renderer::ShadingModel::Toon)
               ? engine::renderer::ShadingModel::Pbr
               : engine::renderer::ShadingModel::Toon;
}
void perturb(engine::renderer::AlphaMode *value) noexcept {
  *value = (*value == engine::renderer::AlphaMode::Mask)
               ? engine::renderer::AlphaMode::Opaque
               : engine::renderer::AlphaMode::Mask;
}

/// One gesture that changes only `field` of the open material must leave
/// exactly one undo step and an unsaved document, and its undo must bring
/// the buffer back. Returns 0 or a failure code offset by `base`.
template <typename Mutate>
int check_single_field_gesture(int base, Mutate mutate) noexcept {
  if (!write_file(kOsPath, "{\"version\":4,\"roughness\":0.3}")) {
    return base + 1;
  }
  MaterialEditScope scope;
  const auto finish = [&](int result) noexcept {
    remove_file(kOsPath);
    return result;
  };
  if (!scope.valid()) {
    return finish(base + 2);
  }
  open_material_editor(kVirtualPath);
  MaterialEditorState &state = material_editor_state();
  if (!state.found || material_editor_is_dirty()) {
    return finish(base + 3);
  }
  const engine::renderer::Material before = state.buffer;
  const engine::renderer::MaterialTextureSlots beforeSlots = state.textureSlots;
  mutate(&state.buffer);
  material_editor_apply_frame(before, beforeSlots, true, false);
  if (!material_editor_history().can_undo()) {
    return finish(base + 4); // the change left no undo step
  }
  if (!material_editor_is_dirty()) {
    return finish(base + 5); // the change left the document reading saved
  }
  // Undo restores the live record, which is what the panel re-reads.
  if (!material_editor_history().undo() ||
      (engine::renderer::material_changed_fields(
           before, beforeSlots,
           engine::runtime::editor_load_material(kVirtualPath).params,
           beforeSlots) != 0U)) {
    return finish(base + 6); // undo did not bring the field back
  }
  return finish(0);
}

/// EXPECTATION (#1054): every authored parameter the material table lists
/// -- the shading model included -- is an undoable, dirtying edit on its
/// own. Driven from the table, so a field added later is covered too.
int check_every_field_is_an_undo_step() noexcept {
  int base = 100;
  int result = 0;
#define ENGINE_CHECK_FIELD(name, member, key)                                  \
  if (result == 0) {                                                           \
    result = check_single_field_gesture(                                       \
        base,                                                                  \
        [](engine::renderer::Material *m) noexcept { perturb(&m->member); });  \
    base += 10;                                                                \
  }
  ENGINE_MATERIAL_PARAM_FIELDS(ENGINE_CHECK_FIELD)
#undef ENGINE_CHECK_FIELD
  return result;
}

/// EXPECTATION (#987): saving a material whose file changed on disk since
/// it was opened stops with the file untouched and diskConflict set;
/// Overwrite then writes the edits, and a later save with no change on
/// disk goes straight through. A file deleted on disk is written again.
int check_save_over_external_change() noexcept {
  if (!write_file(kOsPath, "{\"version\":4,\"roughness\":0.3}")) {
    return 200;
  }
  MaterialEditScope scope;
  const auto finish = [&](int result) noexcept {
    remove_file(kOsPath);
    return result;
  };
  if (!scope.valid()) {
    return finish(201);
  }
  open_material_editor(kVirtualPath);
  MaterialEditorState &state = material_editor_state();
  if (!state.found) {
    return finish(202);
  }
  const engine::renderer::Material before = state.buffer;
  const engine::renderer::MaterialTextureSlots beforeSlots = state.textureSlots;
  state.buffer.roughness = 0.8F;
  material_editor_apply_frame(before, beforeSlots, true, false);

  // A teammate's version lands on disk under the open material.
  constexpr const char *kTheirs = "{\"version\":4,\"roughness\":0.05}";
  char onDisk[256] = {};
  if (!write_file(kOsPath, kTheirs)) {
    return finish(203);
  }
  if (save_material_editor() || !state.diskConflict ||
      !read_file(kOsPath, onDisk, sizeof(onDisk)) ||
      (std::strcmp(onDisk, kTheirs) != 0) || !material_editor_is_dirty()) {
    return finish(204); // the save wrote over the changed file
  }
  if (!save_material_editor_overwrite() || state.diskConflict ||
      material_editor_is_dirty() ||
      !read_file(kOsPath, onDisk, sizeof(onDisk)) ||
      (std::strstr(onDisk, "0.8") == nullptr)) {
    return finish(205);
  }
  // Its own write is not a conflict for the next save.
  if (!save_material_editor() || state.diskConflict) {
    return finish(206);
  }
  // Deleted on disk: nothing there is lost, so Save writes it again.
  remove_file(kOsPath);
  const engine::renderer::Material edited = state.buffer;
  const engine::renderer::MaterialTextureSlots editedSlots = state.textureSlots;
  state.buffer.roughness = 0.6F;
  material_editor_apply_frame(edited, editedSlots, true, false);
  if (!save_material_editor() || state.diskConflict ||
      !read_file(kOsPath, onDisk, sizeof(onDisk)) ||
      (std::strstr(onDisk, "0.6") == nullptr)) {
    return finish(207);
  }
  return finish(0);
}

/// Whether `values` holds `name` as a Float of exactly `x`.
bool holds_float(const engine::renderer::MaterialParameterValues &values,
                 const char *name, float x) noexcept {
  const engine::renderer::AuthoredParameter *value =
      engine::renderer::find_authored_parameter(values, name);
  return (value != nullptr) &&
         (value->kind == engine::renderer::AuthoredParameterKind::Float) &&
         exactly_equal(value->value.x, x);
}

/// EXPECTATION (#899): an edit to the material's own parameter values
/// applies live, is one undo step that undo and redo round trip, and Save
/// writes the values the material then authors.
int check_parameter_edit_and_undo() noexcept {
  if (!write_file(kOsPath, "{\"version\":4,\"parameters\":{\"u_a\":0.5}}")) {
    return 400;
  }
  MaterialEditScope scope;
  const auto finish = [&](int result) noexcept {
    remove_file(kOsPath);
    return result;
  };
  if (!scope.valid()) {
    return finish(401);
  }
  open_material_editor(kVirtualPath);
  MaterialEditorState &state = material_editor_state();
  if (!state.found || !holds_float(state.parameters, "u_a", 0.5F)) {
    return finish(402); // opening did not show the document's values
  }
  const engine::renderer::MaterialParameterValues before = state.parameters;
  engine::renderer::AuthoredParameter edited =
      *engine::renderer::find_authored_parameter(state.parameters, "u_a");
  edited.value.x = 0.9F;
  engine::renderer::AuthoredParameter added{};
  std::snprintf(added.name.data(), added.name.size(), "%s", "u_b");
  added.value.x = 2.0F;
  if (!engine::renderer::put_authored_parameter(state.parameters, edited) ||
      !engine::renderer::put_authored_parameter(state.parameters, added)) {
    return finish(403);
  }
  material_editor_apply_frame(state.buffer, state.textureSlots, true, false,
                              &before);
  const auto live = []() noexcept {
    return engine::runtime::editor_load_material(kVirtualPath).parameters;
  };
  if (!holds_float(live(), "u_a", 0.9F) || !holds_float(live(), "u_b", 2.0F) ||
      !material_editor_is_dirty()) {
    return finish(404); // the edit did not apply live
  }
  if (!material_editor_history().undo() || !holds_float(live(), "u_a", 0.5F) ||
      (engine::renderer::find_authored_parameter(live(), "u_b") != nullptr)) {
    return finish(405); // undo did not bring the values back
  }
  if (!engine::renderer::same_authored_parameters(state.parameters, before)) {
    return finish(408); // the panel kept the undone values
  }
  if (!material_editor_history().redo() || !holds_float(live(), "u_b", 2.0F)) {
    return finish(406); // redo did not re-apply them
  }
  char onDisk[512] = {};
  if (!save_material_editor() || !read_file(kOsPath, onDisk, sizeof(onDisk)) ||
      (std::strstr(onDisk, "\"u_b\"") == nullptr)) {
    return finish(407); // Save did not write the values
  }
  return finish(0);
}

/// EXPECTATION (#644): picking an authored surface as the material's
/// program applies live, is one undo step, and Save writes it as the
/// surface's identity; undo hands the material back to its shading model.
int check_program_edit_and_save() noexcept {
  if (!write_file(kOsPath, "{\"version\":4,\"shadingModel\":\"toon\"}")) {
    return 500;
  }
  MaterialEditScope scope;
  const auto finish = [&](int result) noexcept {
    remove_file(kOsPath);
    return result;
  };
  if (!scope.valid()) {
    return finish(501);
  }
  constexpr const char *kSurfacePath =
      "edmatpanel/editor_material_toon.surface";
  const auto surface = engine::tests::catalog_material_asset(
      scope.serviceCatalog.get(), kSurfacePath,
      engine::content::AssetTypeTag::Surface);
  open_material_editor(kVirtualPath);
  MaterialEditorState &state = material_editor_state();
  if ((surface.text[0] == '\0') || !state.found ||
      (state.buffer.program != 0U)) {
    return finish(502);
  }
  const engine::renderer::Material before = state.buffer;
  const engine::renderer::MaterialTextureSlots beforeSlots = state.textureSlots;
  const std::uint64_t surfaceId =
      engine::content::make_asset_id_from_path(kSurfacePath);
  state.buffer.program = surfaceId;
  material_editor_apply_frame(before, beforeSlots, true, false);
  const auto live = []() noexcept {
    return engine::runtime::editor_load_material(kVirtualPath).params.program;
  };
  if ((live() != surfaceId) || !material_editor_is_dirty() ||
      !material_editor_history().can_undo()) {
    return finish(503); // the pick did not apply live as one step
  }
  char expected[96] = {};
  std::snprintf(expected, sizeof(expected), "\"program\": \"%s\"",
                surface.text);
  char onDisk[512] = {};
  if (!save_material_editor() || !read_file(kOsPath, onDisk, sizeof(onDisk)) ||
      (std::strstr(onDisk, expected) == nullptr)) {
    return finish(504); // Save did not write the program
  }
  if (!material_editor_history().undo() || (live() != 0U)) {
    return finish(505); // undo did not hand back the shading model
  }
  return finish(0);
}

int main() {
  if (!engine::core::initialize_vfs()) {
    return 1;
  }
  if (!engine::core::mount(kMountPrefix, ".")) {
    engine::core::shutdown_vfs();
    return 2;
  }

  int result = check_open_loads_state();
  if (result == 0) {
    result = check_live_edit_and_undo();
  }
  if (result == 0) {
    result = check_save_and_reload();
  }
  if (result == 0) {
    result = check_close_keeps_live_edit();
  }
  if (result == 0) {
    result = check_world_clear_resets_editor();
  }
  if (result == 0) {
    result = check_undo_returns_field_to_parent();
  }
  if (result == 0) {
    result = check_every_field_is_an_undo_step();
  }
  if (result == 0) {
    result = check_save_over_external_change();
  }
  if (result == 0) {
    result = check_undo_shows_in_panel();
  }
  if (result == 0) {
    result = check_parameter_edit_and_undo();
  }
  if (result == 0) {
    result = check_program_edit_and_save();
  }

  engine::core::shutdown_vfs();
  if (result != 0) {
    std::fprintf(stderr, "editor_material_edit_test failed: %d\n", result);
    return result;
  }
  std::printf("editor_material_edit_test: all tests passed\n");
  return 0;
}
