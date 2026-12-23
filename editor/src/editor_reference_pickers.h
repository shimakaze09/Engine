// Declares the editor's searchable reference-picker widgets:
// an entity picker backed by the live World's names/liveness and an asset
// picker backed by the asset database, both with a broken-reference state
// (missing/stale ids render a warning with repair/clear actions instead of
// silently becoming zero). The filter/search logic is factored into pure
// functions so it is headless-testable without driving ImGui.

#pragma once

#include <cstddef>
#include <cstdint>

#include "engine/content/asset_metadata.h"
#include "engine/runtime/world.h"

namespace engine::editor {

/// Restricts an entity picker's candidates: `test` is called with
/// `context` for each named entity, and a null `test` allows every one.
/// The context lets one test serve many fields, such as "carries the
/// component this script property names".
struct EntityPickerFilter final {
  bool (*test)(const runtime::World &world, runtime::Entity entity,
               const void *context) noexcept = nullptr;
  const void *context = nullptr;
};

/// One entity-picker search hit: a persistent id (survives delete/re-create,
/// matching the rest of the editor's undo/redo targeting convention) plus
/// its display name.
struct EntityPickerResult final {
  runtime::PersistentId persistentId = runtime::kInvalidPersistentId;
  char name[runtime::NameComponent::kMaxNameLength + 1U] = {};
};

/// Searches the world's alive entities that have a NameComponent for those
/// whose label (entity_display_label, so one with an empty name is found by
/// what the Entities panel calls it) contains `query` in any case ("" matches
/// each of them), kept to the entities `filter` accepts.
/// Writes up to maxResults hits ordered by ascending entity index (stable,
/// deterministic across calls) and returns the count written. Pure/headless:
/// takes the World by reference, no ImGui dependency.
std::size_t filter_entities_by_name(const runtime::World &world,
                                    const char *query,
                                    EntityPickerResult *outResults,
                                    std::size_t maxResults,
                                    EntityPickerFilter filter = {}) noexcept;

/// True when `persistentId` resolves to a live entity in `world` (the
/// liveness/world-identity validation an entity reference picker and its
/// broken-reference state need).
bool entity_reference_is_live(const runtime::World &world,
                              runtime::PersistentId persistentId) noexcept;

/// Draws a searchable combo box for a PersistentId entity reference field
/// on its property row (begin_property). Shows the referenced entity's
/// live name, and under the row a broken-reference warning with a Clear
/// button when the id no longer resolves. Returns true when the
/// caller should treat *value as changed (the caller stages/commits the
/// edit through the usual gesture path so it stays undoable). `filter`
/// restricts the searchable candidate list (e.g. "only SceneCapture
/// entities"); the default allows every named entity.
bool draw_entity_reference_picker(const char *label,
                                  runtime::PersistentId *value,
                                  EntityPickerFilter filter = {}) noexcept;

/// Draws a searchable combo box for an AssetId reference field of the given
/// type on its property row. Shows the referenced asset's registered path,
/// and under the row a broken-reference warning with a Clear button when
/// the id is unregistered.
/// Returns true when the caller should treat *value as changed.
///
/// `outRef` is where the picked asset's persistent identity goes, for a
/// field a document saves: the id says where the bytes are this session,
/// the reference is what the document names, and the two are written
/// together so a save can never carry one without the other. It stays
/// null for a field that is addressed by id alone and never serialized,
/// such as a material's texture slots.
///
/// `emptyName` names what an empty reference means, for a field whose
/// empty value is a real thing, as a mesh with no material draws with the
/// Default Material: the field shows it, symbol and all, and the list
/// offers it in place of None. Null shows an empty reference as None.
bool draw_asset_reference_picker(const char *label,
                                 content::AssetTypeTag typeTag,
                                 std::uint64_t *value,
                                 core::AssetRef *outRef = nullptr,
                                 const char *emptyName = nullptr) noexcept;

/// Draws a searchable combo box for a VFS path reference (script and
/// animation-controller fields, which are addressed by path rather than by
/// asset-database id). Scans the editor asset root under the configured
/// mount for files ending in `extension` ("" disables the extension
/// filter). Draws on its property row, and under it a broken-reference
/// warning with a Clear button when pathBuffer is non-empty but does not
/// resolve to a file on disk. Returns
/// true when pathBuffer changed this call; the caller stages the change
/// through the usual gesture path.
bool draw_path_reference_picker(const char *label, char *pathBuffer,
                                std::size_t pathBufferSize,
                                const char *extension) noexcept;

/// The part of the virtual path `path` after its last '/', as a reference
/// field names what it holds; `path` itself when it has none. Any thread.
const char *path_leaf(const char *path) noexcept;

/// The list draw_path_reference_picker opens, without its None, for a popup
/// the caller has open: a search, then the project's files ending in
/// `extension` that match it, the one `pathBuffer` names checked. True when
/// a choice wrote `pathBuffer`. Main thread.
bool draw_path_choices(const char *extension, char *pathBuffer,
                       std::size_t pathBufferSize) noexcept;

} // namespace engine::editor
