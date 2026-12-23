// Declares the model prefab cook: a glTF's node hierarchy written as one
// prefab whose members carry each node's transform and the cooked mesh of
// each of its primitives, as Unity's model importer makes a prefab of a
// model file and Godot imports one as a scene.

#pragma once

#include <cstddef>
#include <optional>
#include <string>
#include <vector>

#include <cgltf.h>

#include "cooked_documents.h"
#include "engine/core/asset_identity.h"
#include "packer_shared.h"

namespace engine::tools {

/// One primitive the cook wrote, and the file it went to: under
/// primitivesAsSections, every primitive of a glTF mesh goes to that
/// mesh's one file.
struct CookedPrimitive final {
  std::size_t mesh = 0U;
  std::size_t primitive = 0U;
  std::string path{};
};

/// One glTF material the cook made a material sub-asset of, and the file
/// it is.
struct CookedMaterial final {
  const cgltf_material *material = nullptr;
  std::string path{};
  /// Set when the file is an asset of its own that had the path before the
  /// cook wanted it, and so stands for the material: its reference, nil
  /// when its .meta cannot be read.
  std::optional<core::AssetRef> ownRef{};
};

/// What the model prefab is built from.
struct ModelPrefabCook final {
  /// The source, for what is said about it.
  const char *inputPath = nullptr;
  /// Where the prefab goes: "<stem>.prefab" beside the cooked meshes.
  std::string prefabPath{};
  /// The root's name: the source's stem.
  std::string rootName{};
  /// What the names of the cooked files start with (cooked_outputs_stem),
  /// which the local ids the prefab names them by leave out; "" when they
  /// have none, so it names no mesh.
  std::string outputsStem{};
  /// The up-axis conversion and scale the meshes were cooked with, which
  /// every node transform takes too.
  const ImportSettings *settings = nullptr;
  /// Every primitive cooked, so a node's primitive names its mesh.
  const std::vector<CookedPrimitive> *primitives = nullptr;
  /// Every glTF material cooked as a material sub-asset, so a mesh of
  /// sections names each section's; null when none was.
  const std::vector<CookedMaterial> *materials = nullptr;
};

/// Cooks the prefab of `data`'s default scene (else its first, else
/// every parentless node): a root named after the source with each scene
/// root node under it, every node an entity with its name and local
/// transform, carrying its mesh's one cooked primitive itself, its mesh
/// of sections itself under primitivesAsSections, or else one child per
/// cooked primitive when it has several. A mesh names its (first)
/// primitive's glTF material's base colour, metallic, roughness and (when
/// blended) alpha. Skin joints are left out: a skinned mesh animates through
/// its cooked skeleton, not through entities. The prefab goes to
/// `documents`, whose source's identity names every cooked mesh, and which
/// keeps a file its author changed. Returns 0 then, and for a source with no
/// identity, which has no prefab, after a warning;
/// otherwise returns the packer's exit code after explaining the failure on
/// stderr.
int cook_model_prefab(const cgltf_data &data, const ModelPrefabCook &cook,
                      DocumentWriter *documents);

} // namespace engine::tools
