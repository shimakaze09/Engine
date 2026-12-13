// Declares the reader of a material document's "parameters" object: the
// values it authors for its program's parameters, by name
// (material_parameter_values.h), each a number, two to four numbers, or,
// under a parent, null to drop an inherited value.

#pragma once

#include "engine/core/json.h"
#include "engine/renderer/material_parameter_values.h"

namespace engine::renderer {

/// Reads `root`'s "parameters" object, if any, into `out`. A name that
/// does not fit whole, a name given twice, a malformed value, null in a
/// material with no parent (`hasParent` false) or a seventeenth name
/// refuses the document, logged against `virtualPath`; so does a texture
/// value, until documents resolve texture parameters. Allocates nothing.
bool read_material_parameters(const core::JsonParser &parser,
                              const core::JsonValue &root, bool hasParent,
                              const char *virtualPath,
                              MaterialParameterValues *out) noexcept;

} // namespace engine::renderer
