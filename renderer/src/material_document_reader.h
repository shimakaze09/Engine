// Declares the readers a material document's references and parameter
// values share with the material loader: the document being read, a
// reference to a catalogued asset, and the "parameters" object, whose
// values (material_parameter_values.h) are each a number, two to four
// numbers, a texture reference, or, under a parent, null to drop an
// inherited value.

#pragma once

#include "engine/content/asset_catalog.h"
#include "engine/core/json.h"
#include "engine/renderer/asset_database.h"
#include "engine/renderer/material_parameter_values.h"

namespace engine::renderer {

/// The document a reader step reads: its parser, the catalog its
/// references resolve through, its path for diagnostics, and whether it
/// names a parent.
struct DocumentReader final {
  const core::JsonParser &parser;
  const content::AssetCatalog &catalog;
  const char *virtualPath = nullptr;
  bool hasParent = false;
};

/// Reads the reference at `value` and finds the catalogued asset it names.
/// Null, logged against the document as `what`, when the text is not a
/// reference, when the catalog has no asset by that identity, or when the
/// asset it names is not of `type`: a material that loaded with the
/// reference quietly gone would save back without it.
const content::AssetMetadata *read_catalogued_ref(const DocumentReader &reader,
                                                  const core::JsonValue &value,
                                                  content::AssetTypeTag type,
                                                  const char *what) noexcept;

/// Reads an optional reference to an asset the material depends on -- a
/// texture slot's, or the "program" surface's -- at `key` of `object`:
/// strict when present, `*outId` untouched when absent, so it keeps the
/// parent's. A present value is the asset's reference, resolved through
/// the catalog to the id this session knows it by and checked to be of
/// `type`, and recorded as a dependency edge on `metadata`; null clears
/// `*outId` in a material with a parent and refuses one without. False,
/// logged against the document, on any refusal.
bool read_optional_dependency_ref(const DocumentReader &reader,
                                  const core::JsonValue &object,
                                  const char *key, content::AssetTypeTag type,
                                  content::AssetMetadata *metadata,
                                  content::AssetId *outId) noexcept;

/// Reads `root`'s "textures" object, if any, into `slots`, adding each
/// texture to `metadata`'s dependencies. A slot is a reference, null to
/// clear an inherited one, or {"texture": <reference>, "uvSet": 0 or 1}
/// for the mesh's UV set it samples (MaterialTextureSlots::secondUvSet);
/// a slot the document leaves out keeps what `slots` holds. False, logged
/// against the document, for anything else.
bool read_texture_refs(const DocumentReader &reader,
                       const core::JsonValue &root,
                       content::AssetMetadata *metadata,
                       MaterialTextureSlots *slots) noexcept;

/// Reads `root`'s "parameters" object, if any, into `out`, adding each
/// texture a value names to `metadata`'s dependencies. A name that does
/// not fit whole, a name given twice, a malformed value, a reference that
/// does not name a catalogued texture, null in a material with no parent,
/// or a seventeenth name refuses the document, logged against its path.
/// Allocates nothing.
bool read_material_parameters(const DocumentReader &reader,
                              const core::JsonValue &root,
                              content::AssetMetadata *metadata,
                              MaterialParameterValues *out) noexcept;

} // namespace engine::renderer
