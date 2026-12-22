// Declares the Inspector's generic, metadata-driven reflected-field drawer:
// walks core::TypeRegistry for a component type and renders
// each field using editor_inspector_metadata's semantic hints instead of a
// per-Kind raw-value widget.

#pragma once

#include <array>
#include <cstddef>
#include <cstdint>

#include "editor_inspector_metadata.h"
#include "engine/core/reflect.h"

namespace engine::editor {

/// A component's rows: the reflected fields of its type that an instance
/// shows, in the order they stand, which is the type's but for two things:
/// what a switch turns on or off stands right under the switch, and the
/// fields of one category stand together, where its first one does.
struct FieldRows final {
  std::array<const core::TypeField *, core::TypeDescriptor::kMaxFields>
      fields{};
  std::size_t count = 0U;
  /// Whether they fall into several categories, each then under a heading.
  bool headed = false;
};

/// The rows of `instance`, a component of the type `desc` describes: every
/// field but the advanced ones, unless `showAdvanced`, and those of a mode
/// the component is not in. The fields are `desc`'s own.
FieldRows field_rows(const core::TypeDescriptor &desc, void *instance,
                     bool showAdvanced) noexcept;

/// Draws the heading that row `index` of `rows` stands first under, where
/// it starts another category than `*category`, the one the rows above are
/// in (null before the first), and notes its own there. UI thread.
void head_field_row(const core::TypeDescriptor &desc, const FieldRows &rows,
                    std::size_t index, const char **category) noexcept;

/// Draws `mask` as a property row whose menu lists `set`'s layers by name,
/// each checked while its bit is set, under Everything and Nothing; the
/// field shows the names chosen, cut to fit. Sets *modified (when non-null)
/// when a bit changes; leaves it alone otherwise. UI thread.
void draw_layer_mask_field(const char *label, std::uint32_t &mask,
                           bool *modified,
                           LayerNameSet set = LayerNameSet::Collision) noexcept;

/// Draws every reflected field of `typeName` found at `instance`, applying
/// editor_inspector_metadata display/range/widget hints; returns true if
/// any field's value changed this frame. A drag or slider changes the
/// value as it moves; a typed field changes it once, when the edit ends
/// (Enter, Tab or a click elsewhere), so half-typed text never reaches
/// the component. Fields marked advanced in their
/// metadata are skipped unless `showAdvanced` is set (the Inspector's
/// progressive-disclosure Advanced toggle). A field with no widget in
/// core::TypeField::Kind (there is no Uint64/Enum kind yet) simply cannot
/// be reached this way -- those fields belong to a component's custom
/// drawer instead (editor_panels_inspector_custom.h). Fields of several
/// categories stand under a heading each, except those of `openCategory`,
/// which the caller's own rows above began (nullptr when it drew none).
/// The rows stand as field_rows orders them, and one that its switch turns
/// off is greyed and says which switch to turn.
bool draw_reflected_component_fields(
    const char *typeName, void *instance, bool showAdvanced,
    const char *openCategory = nullptr) noexcept;

/// Draws exactly one reflected field of `typeName` at `instance` by field
/// name, using the same per-Kind widgets and metadata hints as
/// draw_reflected_component_fields; the multi-select Inspector
/// calls this once per field on a scratch representative instance instead
/// of the whole-component loop, so it can tell which single field changed
/// and never clobbers a sibling field that is still mixed across the
/// selection. `labelSuffix` (nullptr for none) is appended verbatim to the
/// field's label -- the multi Inspector passes " (mixed)". Returns true if
/// the field's value changed this frame; false (no-op) on an unknown type/
/// field name or an advanced field hidden by `showAdvanced`.
bool draw_reflected_field(const char *typeName, const char *fieldName,
                         void *instance, const char *labelSuffix,
                         bool showAdvanced) noexcept;

} // namespace engine::editor
