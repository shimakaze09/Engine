// Implements JSON material asset loading with parent-chain (instance)
// resolution and texture-handle resolution for the Engine renderer system.

#include "engine/renderer/material_loader.h"

#include <algorithm>
#include <array>
#include <cstddef>
#include <cstdio>
#include <cstring>
#include <filesystem>
#include <string>
#include <system_error>

#include "engine/content/asset_identity.h"
#include "engine/content/asset_ref_json.h"
#include "engine/core/diagnostic.h"
#include "engine/core/json.h"
#include "engine/core/logging.h"
#include "engine/core/vfs.h"
#include "engine/math/vec2.h"
#include "engine/math/vec3.h"
#include "engine/renderer/material_inheritance.h"
#include "material_document_reader.h"

namespace engine::renderer {

namespace {

constexpr const char *kMaterialLogChannel = "material";

/// Logs a material load failure with the offending path; always false.
bool log_material_error(const char *virtualPath, const char *message) noexcept {
  core::log_path_diagnostic(core::LogLevel::Error, kMaterialLogChannel,
                            (virtualPath != nullptr) ? virtualPath : "<null>",
                            message);
  return false;
}

/// Reads an optional Vec3 field; strict when present, untouched when absent.
bool read_optional_vec3(const core::JsonParser &parser,
                        const core::JsonValue &object, const char *key,
                        math::Vec3 *outValue) noexcept {
  core::JsonValue field{};
  if (!parser.get_object_field(object, key, &field)) {
    return true;
  }

  float components[3] = {};
  if (!parser.as_float_array(field, components, 3U)) {
    return false;
  }

  *outValue = math::Vec3(components[0], components[1], components[2]);
  return true;
}

/// Reads an optional Vec2 field; strict when present, untouched when absent.
bool read_optional_vec2(const core::JsonParser &parser,
                        const core::JsonValue &object, const char *key,
                        math::Vec2 *outValue) noexcept {
  core::JsonValue field{};
  if (!parser.get_object_field(object, key, &field)) {
    return true;
  }

  float components[2] = {};
  if (!parser.as_float_array(field, components, 2U)) {
    return false;
  }

  *outValue = math::Vec2(components[0], components[1]);
  return true;
}

/// Reads an optional float field; strict when present, untouched when absent.
bool read_optional_float(const core::JsonParser &parser,
                         const core::JsonValue &object, const char *key,
                         float *outValue) noexcept {
  core::JsonValue field{};
  if (!parser.get_object_field(object, key, &field)) {
    return true;
  }

  return parser.as_float(field, outValue);
}

/// Reads an optional "alphaMode" string field ("opaque"/"mask"/"blend");
/// strict when present (unknown text rejects the load), untouched when
/// absent.
bool read_optional_alpha_mode(const core::JsonParser &parser,
                              const core::JsonValue &object, const char *key,
                              AlphaMode *outValue) noexcept {
  core::JsonValue field{};
  if (!parser.get_object_field(object, key, &field)) {
    return true;
  }

  char text[16] = {};
  if (!parser.copy_string(field, text, sizeof(text))) {
    return false;
  }

  if (std::strcmp(text, "opaque") == 0) {
    *outValue = AlphaMode::Opaque;
  } else if (std::strcmp(text, "mask") == 0) {
    *outValue = AlphaMode::Mask;
  } else if (std::strcmp(text, "blend") == 0) {
    *outValue = AlphaMode::Blend;
  } else {
    return false;
  }
  return true;
}

/// Reads the optional shadingModel field. Absent keeps the caller's
/// value, which inherits the parent's where a material has one and is
/// physically-based otherwise. A present-but-unknown name refuses the
/// load: silently lighting a surface by a model the author did not ask
/// for is a wrong picture, not a default.
bool read_optional_shading_model(const core::JsonParser &parser,
                                 const core::JsonValue &object, const char *key,
                                 ShadingModel *outValue) noexcept {
  core::JsonValue field{};
  if (!parser.get_object_field(object, key, &field)) {
    return true;
  }

  char text[16] = {};
  if (!parser.copy_string(field, text, sizeof(text))) {
    return false;
  }

  if (std::strcmp(text, "pbr") == 0) {
    *outValue = ShadingModel::Pbr;
  } else if (std::strcmp(text, "toon") == 0) {
    *outValue = ShadingModel::Toon;
  } else if (std::strcmp(text, "unlit") == 0) {
    *outValue = ShadingModel::Unlit;
  } else {
    return false;
  }
  return true;
}

/// One overload per material field type, so the field table can read
/// every field through one name.
bool read_field(const core::JsonParser &parser, const core::JsonValue &object,
                const char *key, math::Vec3 *out) noexcept {
  return read_optional_vec3(parser, object, key, out);
}
bool read_field(const core::JsonParser &parser, const core::JsonValue &object,
                const char *key, math::Vec2 *out) noexcept {
  return read_optional_vec2(parser, object, key, out);
}
bool read_field(const core::JsonParser &parser, const core::JsonValue &object,
                const char *key, float *out) noexcept {
  return read_optional_float(parser, object, key, out);
}
bool read_field(const core::JsonParser &parser, const core::JsonValue &object,
                const char *key, AlphaMode *out) noexcept {
  return read_optional_alpha_mode(parser, object, key, out);
}
bool read_field(const core::JsonParser &parser, const core::JsonValue &object,
                const char *key, ShadingModel *out) noexcept {
  return read_optional_shading_model(parser, object, key, out);
}

/// Reads an optional reference to an asset the material depends on -- a
/// texture slot in the "textures" object, or the "program" surface:
/// strict when present, keeps the parent-inherited id when absent
/// (matching every other override field in this schema). A present
/// value is the asset's reference, resolved through the catalog to the
/// id this session knows it by and checked to be of `type`, and recorded
/// as a dependency edge on the owning material's in-progress metadata
/// record.
bool read_optional_dependency_ref(const DocumentReader &reader,
                                  const core::JsonValue &object,
                                  const char *key, content::AssetTypeTag type,
                                  content::AssetMetadata *metadata,
                                  content::AssetId *outId) noexcept {
  core::JsonValue field{};
  if (!reader.parser.get_object_field(object, key, &field)) {
    return true;
  }
  // null clears a reference the parent would otherwise supply. Only a
  // child has anything to clear: in a root material an absent reference
  // is already empty, so null there is not a second spelling of it but a
  // mistake.
  if (field.type == core::JsonValue::Type::Null) {
    if (!reader.hasParent) {
      char message[96] = {};
      std::snprintf(message, sizeof(message),
                    "null %s in a material with no parent", key);
      return log_material_error(reader.virtualPath, message);
    }
    *outId = content::kInvalidAssetId;
    return true;
  }

  const content::AssetMetadata *dependency =
      read_catalogued_ref(reader, field, type, key);
  if (dependency == nullptr) {
    return false;
  }
  if (!content::asset_metadata_add_dependency(metadata, dependency->assetId)) {
    return log_material_error(reader.virtualPath,
                              "material dependency table is full");
  }

  *outId = dependency->assetId;
  return true;
}

/// Reads the document's "textures" object, if any, into `slots`, adding
/// each texture to `metadata`'s dependencies.
bool read_texture_refs(const DocumentReader &reader,
                       const core::JsonValue &root,
                       content::AssetMetadata *metadata,
                       MaterialTextureSlots *slots) noexcept {
  core::JsonValue texturesValue{};
  if (!reader.parser.get_object_field(root, "textures", &texturesValue)) {
    return true;
  }
  if (texturesValue.type != core::JsonValue::Type::Object) {
    return log_material_error(reader.virtualPath, "textures must be an object");
  }
  bool texturesOk = true;
#define ENGINE_MATERIAL_READ_TEXTURE(name, slot, handle, key)                  \
  texturesOk = texturesOk &&                                                   \
               read_optional_dependency_ref(reader, texturesValue, key,        \
                                            content::AssetTypeTag::Texture,    \
                                            metadata, &slots->slot);
  ENGINE_MATERIAL_TEXTURE_FIELDS(ENGINE_MATERIAL_READ_TEXTURE)
#undef ENGINE_MATERIAL_READ_TEXTURE
  return texturesOk;
}

/// Whether the values `own` authors fit over what its parent `parentId`
/// resolves to; a loaded parent only, since validation alone has nothing
/// resolved to check against.
bool parameters_fit_chain(const AssetDatabase *database,
                          const content::AssetCatalog *catalog,
                          content::AssetId parentId,
                          const MaterialParameterValues &own) noexcept {
  MaterialParameterValues inherited{};
  return (parentId == content::kInvalidAssetId) ||
         (find_material_params(database, parentId) == nullptr) ||
         (resolve_material_parameter_values(database, catalog, parentId,
                                            &inherited) &&
          apply_authored_parameters(inherited, own));
}

bool load_material_recursive(AssetDatabase *database,
                             content::AssetCatalog *catalog,
                             const char *virtualPath, std::size_t depth,
                             content::AssetId *outId, Material *outParams,
                             MaterialTextureSlots *outSlots) noexcept;

bool validate_material_file(AssetDatabase *database,
                            content::AssetCatalog *catalog,
                            const char *virtualPath,
                            std::size_t depth) noexcept;

/// material_field bits for the fields the document itself names; the rest
/// its parent supplies.
std::uint16_t authored_fields(const core::JsonParser &parser,
                              const core::JsonValue &root) noexcept {
  std::uint16_t authored = 0U;
  core::JsonValue value{};
#define ENGINE_MATERIAL_AUTHORED_PARAM(name, member, key)                      \
  if (parser.get_object_field(root, key, &value)) {                            \
    authored = static_cast<std::uint16_t>(authored | material_field::k##name); \
  }
  ENGINE_MATERIAL_PARAM_FIELDS(ENGINE_MATERIAL_AUTHORED_PARAM)
#undef ENGINE_MATERIAL_AUTHORED_PARAM
  core::JsonValue textures{};
  if (parser.get_object_field(root, "textures", &textures)) {
#define ENGINE_MATERIAL_AUTHORED_TEXTURE(name, slot, handle, key)              \
  if (parser.get_object_field(textures, key, &value)) {                        \
    authored = static_cast<std::uint16_t>(authored | material_field::k##name); \
  }
    ENGINE_MATERIAL_TEXTURE_FIELDS(ENGINE_MATERIAL_AUTHORED_TEXTURE)
#undef ENGINE_MATERIAL_AUTHORED_TEXTURE
  }
  if (parser.get_object_field(root, "program", &value)) {
    authored = static_cast<std::uint16_t>(authored | material_field::kProgram);
  }
  return authored;
}

/// Clears what a material inherits from its parent's record but must
/// resolve for itself. Texture GPU handles are re-derived by
/// resolve_material_textures from the slots every sync, so a slot the
/// document overrides cannot keep showing a stale parent texture; the
/// parameter block is bind_material_parameters' to give each material
/// for the values it resolves to; and the id an authored program was
/// registered under is resolve_material_programs' to find again.
void clear_runtime_state(Material *params) noexcept {
#define ENGINE_MATERIAL_CLEAR_HANDLE(name, slot, handle, key)                  \
  params->handle = kInvalidTextureHandle;
  ENGINE_MATERIAL_TEXTURE_FIELDS(ENGINE_MATERIAL_CLEAR_HANDLE)
#undef ENGINE_MATERIAL_CLEAR_HANDLE
  params->parameters = MaterialParametersHandle{};
  params->authoredProgram = 0U;
}

/// Parses one material file's JSON text and registers the resolved record;
/// both fixed tables are preflighted for space first so the two mutations
/// complete together. The text buffer must stay alive for the whole call:
/// JsonValues reference slices of it. Every mutation happens after
/// every validation step below has already succeeded (the two
/// slot-availability checks are last), so a parse failure at any point
/// leaves a previously registered record for `id` completely untouched.
///
/// With `commit` false it only validates: a parent that is not loaded is
/// validated from its file rather than loaded, and nothing is registered,
/// so reload_material_asset can prove the whole document good before the
/// commit pass loads anything.
bool parse_material_text(AssetDatabase *database,
                         content::AssetCatalog *catalog,
                         const char *virtualPath, const char *text,
                         std::size_t size, std::size_t depth,
                         content::AssetId id, Material *outParams,
                         MaterialTextureSlots *outSlots,
                         bool commit = true) noexcept {
  core::JsonParser parser{};
  if (!parser.parse(text, size)) {
    return log_material_error(virtualPath, "malformed JSON");
  }
  // Every member the reader looks up is recorded, so the ones it never
  // looks up (a newer build's key, a typo) are named once it has loaded.
  core::JsonReadTracker readTracker{};
  if (readTracker.reset_for(text, size)) {
    parser.set_read_tracker(&readTracker);
  }

  const core::JsonValue *root = parser.root();
  if ((root == nullptr) || (root->type != core::JsonValue::Type::Object)) {
    return log_material_error(virtualPath, "root must be an object");
  }

  // Exactly one revision loads, and a file naming none names no revision
  // at all, so it is refused with the rest.
  std::uint32_t version = 0U;
  core::JsonValue versionValue{};
  if (parser.get_object_field(*root, "version", &versionValue) &&
      !parser.as_uint(versionValue, &version)) {
    return log_material_error(virtualPath, "material version is not a number");
  }
  if (version != kMaterialDocumentVersion) {
    return log_material_error(virtualPath, "unsupported material version");
  }

  Material params{};
  MaterialTextureSlots slots{};
  content::AssetId parentId = content::kInvalidAssetId;
  core::JsonValue parentValue{};
  if (parser.get_object_field(*root, "parent", &parentValue)) {
    const content::AssetMetadata *parent =
        read_catalogued_ref({parser, *catalog, virtualPath, false}, parentValue,
                            content::AssetTypeTag::Material, "parent");
    if (parent == nullptr) {
      return false;
    }
    // Loading the parent rewrites its catalog record in place, so the
    // path is copied out rather than read through a record being replaced.
    char parentPath[sizeof(parent->filePath)] = {};
    std::memcpy(parentPath, parent->filePath.data(), sizeof(parentPath));
    const bool parentLoaded =
        find_material_params(database, parent->assetId) != nullptr;
    if (!commit && !parentLoaded) {
      // Validation only: the parent must be loadable, but loading it is
      // the commit pass's to do. Its values do not matter to validity.
      if ((depth + 1U) >= kMaxMaterialParentDepth) {
        return log_material_error(virtualPath,
                                  "parent chain too deep (cycle or depth > 8)");
      }
      if (!validate_material_file(database, catalog, parentPath, depth + 1U)) {
        return log_material_error(virtualPath, "failed to load parent");
      }
      parentId = parent->assetId;
      if (parentId == id) {
        return log_material_error(virtualPath,
                                  "parent chain would become a cycle");
      }
    } else if (!load_material_recursive(database, catalog, parentPath,
                                        depth + 1U, &parentId, &params,
                                        &slots)) {
      return log_material_error(virtualPath, "failed to load parent");
    }
    // A parent already loaded skips the depth walk above, so a reload that
    // names one of its own descendants is caught here instead.
    if (material_chain_contains(catalog, parentId, id)) {
      return log_material_error(virtualPath,
                                "parent chain would become a cycle");
    }
  }
  clear_runtime_state(&params);

  bool fieldsOk = true;
#define ENGINE_MATERIAL_READ_PARAM(name, member, key)                          \
  fieldsOk = fieldsOk && read_field(parser, *root, key, &params.member);
  ENGINE_MATERIAL_PARAM_FIELDS(ENGINE_MATERIAL_READ_PARAM)
#undef ENGINE_MATERIAL_READ_PARAM
  if (!fieldsOk) {
    return log_material_error(virtualPath, "malformed parameter field");
  }

  content::AssetMetadata metadata{};
  metadata.assetId = id;
  metadata.typeTag = content::AssetTypeTag::Material;
  // Registering this record replaces whatever the catalog holds for this
  // path, and the mount walk got there first and resolved the identity
  // this material's sidecar authored. Carry that identity forward: a
  // document names a material by its GUID, so dropping it here would
  // leave every authored reference pointing at nothing, and a save would
  // write back the nil ref the entity was left holding.
  if (const content::AssetMetadata *catalogued =
          find_asset_metadata(catalog, id);
      catalogued != nullptr) {
    metadata.ref = catalogued->ref;
  }
  content::write_metadata_path(&metadata.filePath, virtualPath);
  if ((parentId != content::kInvalidAssetId) &&
      !content::asset_metadata_add_dependency(&metadata, parentId)) {
    return log_material_error(virtualPath,
                              "material dependency table is full");
  }

  const bool hasParent = parentId != content::kInvalidAssetId;
  MaterialParameterValues parameters{};
  const DocumentReader reader{parser, *catalog, virtualPath, hasParent};
  if (!read_texture_refs(reader, *root, &metadata, &slots) ||
      !read_optional_dependency_ref(reader, *root, "program",
                                    content::AssetTypeTag::Surface, &metadata,
                                    &params.program) ||
      !read_material_parameters(reader, *root, &metadata, &parameters)) {
    return false;
  }
  if (!parameters_fit_chain(database, catalog, parentId, parameters)) {
    return log_material_error(virtualPath, "more than 16 parameters with "
                                           "its parent chain's");
  }

  const std::uint16_t overridden = authored_fields(parser, *root);

  if (!material_asset_slot_available(database, id) ||
      !material_parameter_values_available(database, id, parameters)) {
    return log_material_error(virtualPath, "material table is full");
  }
  if (!can_register_asset_metadata(catalog, id)) {
    return log_material_error(virtualPath, "metadata table is full");
  }
  if (!commit) {
    return true;
  }

  if (!register_material_asset(database, id, virtualPath, params)) {
    return log_material_error(virtualPath,
                              "material registration unexpectedly failed");
  }
  if (!register_asset_metadata(catalog, metadata)) {
    return log_material_error(virtualPath,
                              "metadata registration unexpectedly failed");
  }
  if (!set_material_texture_slots(database, id, slots) ||
      !set_material_overrides(database, id, overridden) ||
      !set_material_parameter_values(database, id, parameters)) {
    return log_material_error(virtualPath,
                              "material record update unexpectedly failed");
  }

  if (outParams != nullptr) {
    *outParams = params;
  }
  if (outSlots != nullptr) {
    *outSlots = slots;
  }
  if (commit) {
    char document[320] = {};
    std::snprintf(document, sizeof(document), "material '%s'", virtualPath);
    static_cast<void>(core::json_log_unread_members(
        *root, readTracker, kMaterialLogChannel, document,
        "a top-level key is kept when the material is saved"));
  }
  return true;
}

/// Loads one material file, recursing into its parent first so overrides
/// apply on top of the parent's resolved values.
bool load_material_recursive(AssetDatabase *database,
                             content::AssetCatalog *catalog,
                             const char *virtualPath, std::size_t depth,
                             content::AssetId *outId, Material *outParams,
                             MaterialTextureSlots *outSlots) noexcept {
  if ((database == nullptr) || (catalog == nullptr) ||
      (virtualPath == nullptr) || (virtualPath[0] == '\0')) {
    return log_material_error(virtualPath, "invalid arguments");
  }

  if (depth >= kMaxMaterialParentDepth) {
    return log_material_error(virtualPath,
                              "parent chain too deep (cycle or depth > 8)");
  }

  const content::AssetId id = content::make_asset_id_from_path(virtualPath);

  if (const Material *cached = find_material_params(database, id)) {
    if (outId != nullptr) {
      *outId = id;
    }
    if (outParams != nullptr) {
      *outParams = *cached;
    }
    if (outSlots != nullptr) {
      const MaterialTextureSlots *cachedSlots =
          find_material_texture_slots(database, id);
      *outSlots =
          (cachedSlots != nullptr) ? *cachedSlots : MaterialTextureSlots{};
    }
    return true;
  }

  char *text = nullptr;
  std::size_t size = 0U;
  if (!core::vfs_read_text(virtualPath, &text, &size)) {
    return log_material_error(virtualPath, "failed to read file");
  }

  const bool loaded = parse_material_text(database, catalog, virtualPath, text,
                                          size, depth, id, outParams, outSlots);
  core::vfs_free(text);

  if (loaded && (outId != nullptr)) {
    *outId = id;
  }
  return loaded;
}

/// Validates the material file at `virtualPath` without registering
/// anything; see parse_material_text's commit flag.
bool validate_material_file(AssetDatabase *database,
                            content::AssetCatalog *catalog,
                            const char *virtualPath,
                            std::size_t depth) noexcept {
  char *text = nullptr;
  std::size_t size = 0U;
  if (!core::vfs_read_text(virtualPath, &text, &size)) {
    return log_material_error(virtualPath, "failed to read file");
  }
  const bool valid = parse_material_text(
      database, catalog, virtualPath, text, size, depth,
      content::make_asset_id_from_path(virtualPath), nullptr, nullptr, false);
  core::vfs_free(text);
  return valid;
}

/// What resolving one texture slot did.
enum class SlotOutcome : std::uint8_t {
  /// Nothing new: an empty slot, a lookup, or a failure now recorded.
  Unchanged,
  /// This call promoted the id to Ready.
  Resolved,
  /// The texture table has no room to record the id, Ready or Failed, so
  /// the slot must not be tried again: a load whose result cannot be
  /// recorded is repeated on every call, uploading and leaking a device
  /// texture each time.
  Unregisterable,
};

/// Resolves one texture slot's AssetId into a material's TextureHandle
/// field. An already-Ready or already-Failed id is a cheap lookup, never a
/// reload, and nothing is loaded while there is no table slot to record it.
SlotOutcome resolve_one_texture_slot(AssetDatabase *database,
                                     const content::AssetCatalog *catalog,
                                     content::AssetId textureId,
                                     TextureColorSpace space,
                                     MaterialTextureLoadFn loadFn,
                                     void *userData,
                                     TextureHandle *outHandle) noexcept {
  *outHandle = kInvalidTextureHandle;
  if (textureId == content::kInvalidAssetId) {
    return SlotOutcome::Unchanged;
  }

  const content::AssetState state = texture_asset_state(database, textureId);
  // A texture whose import settings fix its colour space reads the same
  // texels whatever slot asks, so only one left to the slot can conflict.
  if ((state != content::AssetState::Unloaded) &&
      !texture_color_space_authored(
          resolve_texture_asset(database, textureId)) &&
      claim_texture_color_space_conflict(database, textureId, space)) {
    const content::AssetMetadata *metadata =
        find_asset_metadata(catalog, textureId);
    char message[768] = {};
    std::snprintf(message, sizeof(message),
                  "one texture is used as both a colour map (base colour, "
                  "emissive) and a data map; it keeps the colour space it "
                  "was first loaded in, so one of those uses shades wrong "
                  "(set its Color Space import setting to say which it "
                  "holds): %.400s",
                  ((metadata != nullptr) && (metadata->filePath[0] != '\0'))
                      ? metadata->filePath.data()
                      : "(no source path)");
    core::log_message(core::LogLevel::Warning, kMaterialLogChannel, message);
  }
  if (state == content::AssetState::Ready) {
    *outHandle = resolve_texture_asset(database, textureId);
    return SlotOutcome::Unchanged;
  }
  if (state == content::AssetState::Failed) {
    return SlotOutcome::Unchanged;
  }

  const content::AssetMetadata *metadata =
      find_asset_metadata(catalog, textureId);
  const char *path = ((metadata != nullptr) && (metadata->filePath[0] != '\0'))
                         ? metadata->filePath.data()
                         : nullptr;
  if (!texture_asset_slot_available(database, textureId)) {
    char message[512] = {};
    std::snprintf(message, sizeof(message),
                  "texture table is full (%zu textures); material falls back "
                  "to its scalar parameters: %s",
                  database->textureAssets.size(),
                  (path != nullptr) ? path : "(no source path)");
    core::log_message(core::LogLevel::Error, kMaterialLogChannel, message);
    return SlotOutcome::Unregisterable;
  }
  if ((path == nullptr) || (loadFn == nullptr)) {
    static_cast<void>(
        register_texture_asset_failed(database, textureId, path, space));
    *outHandle = kInvalidTextureHandle;
    core::log_message(
        core::LogLevel::Error, kMaterialLogChannel,
        "material texture reference has no resolvable source path");
    return SlotOutcome::Unchanged;
  }

  // Read before the load, so a save that lands during it moves the time
  // off the recorded one and the hot-reload poll picks the file up again.
  const std::int64_t writeTime = texture_input_write_time(path);
  const TextureHandle loaded = loadFn(path, space, userData);
  if (loaded == kInvalidTextureHandle) {
    static_cast<void>(
        register_texture_asset_failed(database, textureId, path, space));
    set_texture_source_write_time(database, textureId, writeTime);
    char message[512] = {};
    std::snprintf(message, sizeof(message),
                 "material texture failed to load; material falls back to "
                 "its scalar parameters: %s",
                 path);
    core::log_message(core::LogLevel::Error, kMaterialLogChannel, message);
    return SlotOutcome::Unchanged;
  }

  // Cannot fail: the slot was checked above and nothing ran in between.
  static_cast<void>(
      register_texture_asset(database, textureId, path, loaded, space));
  set_texture_source_write_time(database, textureId, writeTime);
  *outHandle = loaded;
  return SlotOutcome::Resolved;
}

/// What resolving a material's textures reads and loads through.
struct TextureResolve final {
  AssetDatabase *database = nullptr;
  const content::AssetCatalog *catalog = nullptr;
  MaterialTextureLoadFn loadFn = nullptr;
  void *userData = nullptr;
};

/// Resolves `record`'s texture slots into its Material's handles; returns
/// how many this call loaded.
std::size_t resolve_slot_textures(const TextureResolve &resolve,
                                  MaterialAssetRecord &record) noexcept {
  const MaterialTextureSlots slots = record.textureSlots;
  struct SlotRef final {
    content::AssetId id;
    TextureColorSpace space;
    TextureHandle *handle;
  };
  const SlotRef refs[] = {
#define ENGINE_MATERIAL_SLOT_REF(name, slot, handle, key)                      \
  {slots.slot, material_field::texture_color_space(material_field::k##name),   \
   &record.params.handle},
      ENGINE_MATERIAL_TEXTURE_FIELDS(ENGINE_MATERIAL_SLOT_REF)
#undef ENGINE_MATERIAL_SLOT_REF
  };
  static_assert(sizeof(refs) / sizeof(refs[0]) <= 8U,
                "unregisterableTextureSlots holds one bit per slot");
  std::size_t resolved = 0U;
  for (std::size_t slot = 0U; slot < sizeof(refs) / sizeof(refs[0]); ++slot) {
    const auto bit = static_cast<std::uint8_t>(1U << slot);
    if ((record.unregisterableTextureSlots & bit) != 0U) {
      continue;
    }
    const SlotOutcome outcome = resolve_one_texture_slot(
        resolve.database, resolve.catalog, refs[slot].id, refs[slot].space,
        resolve.loadFn, resolve.userData, refs[slot].handle);
    resolved += (outcome == SlotOutcome::Resolved) ? 1U : 0U;
    if (outcome == SlotOutcome::Unregisterable) {
      record.unregisterableTextureSlots |= bit;
    }
  }
  return resolved;
}

/// Loads each texture `record`'s own parameter values name, as linear
/// data unless the texture's import settings say otherwise; returns how
/// many this call loaded, each counted as a change for
/// bind_material_parameters, which binds the handle.
std::size_t resolve_parameter_textures(const TextureResolve &resolve,
                                       MaterialAssetRecord &record) noexcept {
  if (record.parameterSlot == 0U) {
    return 0U;
  }
  const MaterialParameterValues &values =
      resolve.database->materialParameterValues[record.parameterSlot - 1U];
  std::size_t resolved = 0U;
  for (std::size_t i = 0U; i < values.count; ++i) {
    const auto bit = static_cast<std::uint16_t>(1U << i);
    if ((values.entries[i].kind != AuthoredParameterKind::Texture) ||
        ((record.unregisterableParameterTextures & bit) != 0U)) {
      continue;
    }
    TextureHandle handle = kInvalidTextureHandle;
    const SlotOutcome outcome = resolve_one_texture_slot(
        resolve.database, resolve.catalog, values.entries[i].texture,
        TextureColorSpace::Linear, resolve.loadFn, resolve.userData, &handle);
    resolved += (outcome == SlotOutcome::Resolved) ? 1U : 0U;
    if (outcome == SlotOutcome::Unregisterable) {
      record.unregisterableParameterTextures |= bit;
    }
  }
  if (resolved != 0U) {
    ++resolve.database->materialParametersGeneration;
  }
  return resolved;
}

/// Marks in `named` every texture record a material's slots or its own
/// parameter values name.
void mark_named_textures(
    const AssetDatabase &database,
    std::array<bool, AssetDatabase::kMaxTextureAssets> &named) noexcept {
  const auto mark = [&](content::AssetId id) noexcept {
    const std::uint32_t *slot = (id != content::kInvalidAssetId)
                                    ? database.textureIndex.find(id)
                                    : nullptr;
    if (slot != nullptr) {
      named[*slot] = true;
    }
  };
  for (std::size_t i = 0U; i < database.materialAssets.size(); ++i) {
    if (!database.materialOccupied[i]) {
      continue;
    }
    const MaterialTextureSlots &slots = database.materialAssets[i].textureSlots;
#define ENGINE_MATERIAL_MARK_SLOT(name, slot, handle, key) mark(slots.slot);
    ENGINE_MATERIAL_TEXTURE_FIELDS(ENGINE_MATERIAL_MARK_SLOT)
#undef ENGINE_MATERIAL_MARK_SLOT
  }
  for (std::size_t i = 0U; i < database.materialParameterValues.size(); ++i) {
    const MaterialParameterValues &values = database.materialParameterValues[i];
    for (std::size_t v = 0U;
         database.materialParameterOccupied[i] && (v < values.count); ++v) {
      if (values.entries[v].kind == AuthoredParameterKind::Texture) {
        mark(values.entries[v].texture);
      }
    }
  }
}

} // namespace

std::expected<content::AssetId, MaterialLoadError>
load_material_asset(AssetDatabase *database, content::AssetCatalog *catalog,
                    const char *virtualPath) noexcept {
  if ((database == nullptr) || (catalog == nullptr) ||
      (virtualPath == nullptr) || (virtualPath[0] == '\0')) {
    static_cast<void>(log_material_error(virtualPath, "invalid arguments"));
    return std::unexpected(MaterialLoadError::InvalidArgument);
  }

  const content::AssetId id = content::make_asset_id_from_path(virtualPath);
  if (find_material_params(database, id) != nullptr) {
    return id;
  }

  char *text = nullptr;
  std::size_t size = 0U;
  if (!core::vfs_read_text(virtualPath, &text, &size)) {
    static_cast<void>(log_material_error(virtualPath, "failed to read file"));
    return std::unexpected(MaterialLoadError::Io);
  }

  const bool loaded = parse_material_text(database, catalog, virtualPath, text,
                                          size, 0U, id, nullptr, nullptr);
  core::vfs_free(text);
  if (!loaded) {
    return std::unexpected(MaterialLoadError::Parse);
  }
  return id;
}

std::expected<content::AssetId, MaterialLoadError>
reload_material_asset(AssetDatabase *database, content::AssetCatalog *catalog,
                      const char *virtualPath) noexcept {
  if ((database == nullptr) || (catalog == nullptr) ||
      (virtualPath == nullptr) || (virtualPath[0] == '\0')) {
    static_cast<void>(log_material_error(virtualPath, "invalid arguments"));
    return std::unexpected(MaterialLoadError::InvalidArgument);
  }

  const content::AssetId id = content::make_asset_id_from_path(virtualPath);
  if (material_asset_state(database, id) != content::AssetState::Ready) {
    static_cast<void>(log_material_error(
        virtualPath, "reload requested for a material that was never loaded"));
    return std::unexpected(MaterialLoadError::InvalidArgument);
  }

  char *text = nullptr;
  std::size_t size = 0U;
  if (!core::vfs_read_text(virtualPath, &text, &size)) {
    static_cast<void>(log_material_error(virtualPath, "failed to read file"));
    return std::unexpected(MaterialLoadError::Io);
  }

  // Prepare and validate the whole document, a parent it newly names
  // included, before anything is loaded or registered; only then commit.
  // A failure in either pass leaves the database and the catalog as they
  // were: the previously Ready record keeps serving.
  const bool valid = parse_material_text(database, catalog, virtualPath, text,
                                         size, 0U, id, nullptr, nullptr, false);
  const bool loaded =
      valid && parse_material_text(database, catalog, virtualPath, text, size,
                                   0U, id, nullptr, nullptr);
  core::vfs_free(text);
  if (!loaded) {
    return std::unexpected(MaterialLoadError::Parse);
  }
  static_cast<void>(content::note_asset_reloaded(catalog, id));
  static_cast<void>(propagate_material_to_dependents(database, catalog, id));
  return id;
}

std::size_t load_material_assets_in_directory(
    AssetDatabase *database, content::AssetCatalog *catalog,
    const char *osDirectory, const char *virtualPrefix) noexcept {
  if ((database == nullptr) || (catalog == nullptr) ||
      (osDirectory == nullptr) || (virtualPrefix == nullptr)) {
    return 0U;
  }

  // Discovered names are sorted before registration so record slot
  // layout is deterministic across platforms and directory orders.
  // The material table is the bound: a name past it could not register.
  constexpr std::size_t kMaxDiscovered = AssetDatabase::kMaxMaterialAssets;
  constexpr std::size_t kMaxNameLength = 128U;
  static std::array<std::array<char, kMaxNameLength>, kMaxDiscovered> names{};
  std::size_t nameCount = 0U;

  std::error_code error{};
  std::filesystem::directory_iterator it(osDirectory, error);
  if (error) {
    return 0U;
  }
  for (const std::filesystem::directory_entry &entry : it) {
    if (!entry.is_regular_file(error) || error) {
      continue;
    }
    const std::filesystem::path &path = entry.path();
    if (path.extension() != ".mat") {
      continue;
    }
    if (nameCount >= kMaxDiscovered) {
      log_material_error(osDirectory, "too many material files; rest skipped");
      break;
    }
    const std::string fileName = path.filename().string();
    if (fileName.size() >= kMaxNameLength) {
      log_material_error(fileName.c_str(), "material file name too long");
      continue;
    }
    std::memcpy(names[nameCount].data(), fileName.c_str(),
                fileName.size() + 1U);
    ++nameCount;
  }

  std::sort(names.begin(), names.begin() + static_cast<std::ptrdiff_t>(nameCount),
            [](const std::array<char, kMaxNameLength> &lhs,
               const std::array<char, kMaxNameLength> &rhs) noexcept {
              return std::strcmp(lhs.data(), rhs.data()) < 0;
            });

  std::size_t loaded = 0U;
  for (std::size_t i = 0U; i < nameCount; ++i) {
    char virtualPath[512] = {};
    std::snprintf(virtualPath, sizeof(virtualPath), "%s/%s", virtualPrefix,
                  names[i].data());
    if (load_material_asset(database, catalog, virtualPath).has_value()) {
      ++loaded;
    }
  }
  return loaded;
}

std::size_t resolve_material_textures(AssetDatabase *database,
                                      const content::AssetCatalog *catalog,
                                      MaterialTextureLoadFn loadFn,
                                      void *userData) noexcept {
  if ((database == nullptr) || (catalog == nullptr)) {
    return 0U;
  }

  std::size_t resolvedCount = 0U;
  for (std::size_t i = 0U; i < database->materialAssets.size(); ++i) {
    MaterialAssetRecord &record = database->materialAssets[i];
    if (!database->materialOccupied[i] ||
        (record.state != content::AssetState::Ready)) {
      continue;
    }
    const TextureResolve resolve{database, catalog, loadFn, userData};
    resolvedCount += resolve_slot_textures(resolve, record) +
                     resolve_parameter_textures(resolve, record);
  }
  return resolvedCount;
}

std::size_t release_unreferenced_textures(AssetDatabase *database,
                                          MaterialTextureReleaseFn releaseFn,
                                          void *userData) noexcept {
  if ((database == nullptr) || !database->textureReferencesChanged) {
    return 0U;
  }
  database->textureReferencesChanged = false;

  std::array<bool, AssetDatabase::kMaxTextureAssets> named{};
  mark_named_textures(*database, named);

  std::size_t freed = 0U;
  for (std::size_t slot = 0U; slot < database->textureAssets.size(); ++slot) {
    if (!database->textureOccupied[slot] || named[slot]) {
      continue;
    }
    const content::AssetId id = database->textureAssets[slot].id;
    const TextureHandle handle = database->textureAssets[slot].runtimeTexture;
    if ((handle != kInvalidTextureHandle) && (releaseFn != nullptr)) {
      releaseFn(handle, userData);
    }
    // Cannot fail: the record is occupied and holds no handle once unloaded.
    static_cast<void>(set_texture_asset_state(
        database, id, content::AssetState::Unloaded, kInvalidTextureHandle));
    static_cast<void>(unregister_texture_asset(database, id));
    ++freed;
  }

  if (freed != 0U) {
    for (std::size_t i = 0U; i < database->materialAssets.size(); ++i) {
      database->materialAssets[i].unregisterableTextureSlots = 0U;
      database->materialAssets[i].unregisterableParameterTextures = 0U;
    }
  }
  return freed;
}

} // namespace engine::renderer
