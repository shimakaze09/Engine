// Hands out the Inspector's metadata tables whole, for the suites that hold
// every row to the reflected schema; the editor looks rows up one at a time.

#pragma once

#include <span>

namespace engine::editor {

struct ComponentMetadata;
struct FieldMetadata;

/// Every field's row, in table order.
std::span<const FieldMetadata> field_metadata_rows() noexcept;

/// Every component's row, in table order.
std::span<const ComponentMetadata> component_metadata_rows() noexcept;

} // namespace engine::editor
