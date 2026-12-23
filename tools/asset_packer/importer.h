// Declares the importer contract the packer cooks every source through: an
// importer claims one asset type, names the settings that change its
// cooked bytes, finds the files its source pulls in, and cooks the source
// into outputs the packer then certifies with one cook stamp.
//
// Unity's ScriptedImporter and Godot's EditorImportPlugin share this shape:
// an importer is registered for the types it recognizes, carries a version
// that enters the artifact key, and turns one source plus its settings
// into outputs. Here the type comes from the asset type table rather than
// a list of suffixes, so an importer and the catalog can never disagree
// about what a file is.

#pragma once

#include <cstdint>
#include <string>
#include <vector>

#include "engine/content/asset_type_table.h"
#include "engine/content/import_settings_resolve.h"

#include "cooked_documents.h"
#include "packer_shared.h"
#include "shader_cook.h"

namespace engine::tools {

/// Everything one cook of one source knows before it starts.
struct CookRequest final {
  const char *inputPath = nullptr;
  const char *outputPath = nullptr;
  /// The settings that apply to the source (import_settings_resolve.h).
  const content::ResolvedImportSettings *settings = nullptr;
  /// The source's content hash.
  std::uint64_t sourceHash = 0ULL;
  /// Every file the source depends on, sorted by path.
  const std::vector<DependencyDigest> *dependencies = nullptr;
  /// The cook key the stamp records: the settings hash with the
  /// importer's logic revision folded in.
  std::uint64_t settingsKey = 0ULL;
  /// The shaderc toolchain, for an importer that compiles shaders; null
  /// for the others.
  const ShaderToolchain *shaders = nullptr;
  /// What the cooks before recorded of the output's documents, for the
  /// DocumentWriter an importer adds a document to. Never null.
  const RecordedDocuments *recorded = nullptr;
};

/// What an importer's dependency discovery reads.
struct DependencyQuery final {
  const char *inputPath = nullptr;
  std::uint64_t assetId = 0ULL;
  /// As CookRequest::shaders.
  const ShaderToolchain *shaders = nullptr;
};

/// What a cook produced.
struct CookResult final {
  /// Zero on success, else the packer's exit code for the failure, which
  /// the cook has already explained on stderr.
  int exitCode = 0;
  /// Every file the cook answers for, in the order the stamp lists them.
  CookOutputs outputs{};
  /// One line for stdout once the outputs are certified.
  std::string summary{};
};

/// One importer.
struct Importer final {
  /// Shown in diagnostics.
  const char *name = "";
  /// The asset type whose source files this importer cooks.
  content::AssetTypeTag claims = content::AssetTypeTag::Unknown;
  /// Folded into the cook key, so a change in what the importer does to
  /// the same source and settings recooks every output it made. Bump on
  /// any such change; kCookToolVersion covers output format changes.
  const char *logicRevision = "";
  /// Hashes the settings fields that change the cooked bytes, and only
  /// those: a field that does not change them must not recook.
  std::uint64_t (*hash_settings)(
      const content::ResolvedImportSettings &settings) = nullptr;
  /// Appends the files the source pulls in (a glTF's buffers and images,
  /// the engine shader sources a surface is compiled into) to
  /// `outDependencies`, each with its content hash, or as absent when it is
  /// not there and the source can be cooked without it, so a change to one
  /// recooks; may be null. A source that will not parse appends nothing,
  /// and the cook reports it.
  void (*discover_dependencies)(
      const DependencyQuery &query,
      std::vector<DependencyDigest> *outDependencies) = nullptr;
  /// Cooks the source.
  CookResult (*cook)(const CookRequest &request) = nullptr;
  /// Whether the outputs are certified by a cook stamp beside the output,
  /// which also lets an unchanged source skip its cook. A texture's
  /// thumbnail carries its own checksum and has no stamp.
  bool stamped = true;
  /// Whether the cook compiles shaders, and so needs the toolchain: the
  /// packer refuses the cook without it, and the profiles it cooks join
  /// the cook key.
  bool compilesShaders = false;
  /// The folder the cook writes the outputs and their stamp to, relative
  /// to the source's own: "" beside it, "bgfx/cooked" for a surface, where
  /// the shader system looks for a program's stages. A move or a rename
  /// finds the source's cooked set there.
  const char *cookedFolder = "";
  /// Whether the source names the files its cook depends on, relative to
  /// itself (a glTF its buffers and images), so a move must keep them
  /// where the source finds them. False when the importer finds them
  /// itself (the engine shaders a surface is compiled into), so a moved
  /// stamp records them again from its new folder instead.
  bool sourceNamesDependencies = true;
};

/// The importer that claims `tag`, or nullptr when no type of that tag is
/// cooked: those are read by the engine as authored.
const Importer *find_importer(content::AssetTypeTag tag) noexcept;

/// The glTF mesh importer (gltf_importer.cpp).
extern const Importer kGltfMeshImporter;

/// The authored surface importer (surface_importer.cpp).
extern const Importer kSurfaceImporter;

} // namespace engine::tools
