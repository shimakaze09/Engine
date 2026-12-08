// The input mapper's registry as its bindings document sees it: read whole
// to write a document, replaced whole when one loads. The storage and the
// frame-to-frame action state stay in input_map.cpp; input_map_document.cpp
// reaches them through these calls and nothing else.

#pragma once

#include "engine/core/input_map_types.h"

#include <array>

namespace engine::core {

/// The channel every mapper and bindings-document diagnostic logs under.
inline constexpr const char *kInputMapperLogChannel = "InputMapper";

/// Every action slot, occupied or not, in registry order.
const std::array<InputAction, kMaxInputActions> &mapped_actions() noexcept;
/// Every axis slot, occupied or not, in registry order.
const std::array<InputAxisMapping, kMaxInputAxes> &mapped_axes() noexcept;
/// Replaces every action and axis with a validated document's, and forgets
/// which actions were down, so no edge fires from bindings that are gone.
void replace_mappings(
    const std::array<InputAction, kMaxInputActions> &actions,
    const std::array<InputAxisMapping, kMaxInputAxes> &axes) noexcept;

} // namespace engine::core
