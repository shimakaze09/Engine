// Declares creating a new asset: a folder, or a file of each type the
// editor can author, named before anything is written, as Godot's
// FileSystem dock asks for the name of a New Folder, Scene or Script.
// Nothing that exists is ever replaced, and a new file gets its sidecar
// identity at once, so it can be referenced before the next restart; a
// creation that cannot finish leaves nothing behind. The Assets panel's
// Create menu and the asset_create command both go through here.

#pragma once

#include <cstddef>
#include <cstdint>

#include "editor_asset_index.h"
#include "engine/content/asset_type_table.h"

namespace engine::editor {

/// What can be created, in the Create menu's order.
enum class NewAssetKind : std::uint8_t {
  Folder,
  Scene,
  LuaScript,
  Material,
  ParticleSystem,
  PostProfile,
  Count
};

/// The longest name an author may give a new asset, extension included.
inline constexpr std::size_t kMaxNewAssetName = 128U;

/// The Create menu's label for `kind` ("Folder", "Material", ...).
const char *new_asset_label(NewAssetKind kind) noexcept;

/// The type of asset `kind` is, which gives it its symbol and its file its
/// extension; Unknown for a folder.
content::AssetTypeTag new_asset_type(NewAssetKind kind) noexcept;

/// The name the prompt starts with ("New Material", ...), as Unity's.
const char *new_asset_default_name(NewAssetKind kind) noexcept;

/// The file extension `kind` is written with ("" for a folder).
const char *new_asset_extension(NewAssetKind kind) noexcept;

/// Why a creation was refused.
enum class NewAssetFailure : std::uint8_t {
  None,
  /// The name is empty, "." or "..", holds a separator, a character a
  /// file name cannot hold on Windows or a control character, starts or
  /// ends with a space, ends with a dot, or is longer than
  /// kMaxNewAssetName.
  InvalidName,
  /// The folder does not exist, or is neither the project's asset folder nor
  /// one inside it.
  OutsideProject,
  /// Something already has that name there.
  AlreadyExists,
  /// The path does not fit whole.
  TooLong,
  /// The file or folder, or the new file's sidecar, could not be written.
  WriteFailed,
};

/// A human-readable reason for `failure`.
const char *new_asset_failure_text(NewAssetFailure failure) noexcept;

/// What a creation made, or why it made nothing.
struct NewAssetResult final {
  NewAssetFailure failure = NewAssetFailure::None;
  /// The created folder or file.
  char osPath[kMaxAssetIndexPath] = {};
};

/// True when `name` may name a new asset (see NewAssetFailure::InvalidName).
bool new_asset_name_valid(const char *name) noexcept;

/// Creates a `kind` named `name` in `folderOsPath` ("" is the asset
/// root), with the kind's extension added unless `name` already ends with
/// it: an empty folder, an empty scene, a script with the empty lifecycle
/// hooks, or a material, Particle System or Post Profile of the engine's
/// defaults. A file is given its sidecar identity and catalogued; if that
/// fails the file is removed. The asset index is rebuilt on success. A
/// refusal writes nothing.
NewAssetResult create_new_asset(NewAssetKind kind, const char *folderOsPath,
                                const char *name) noexcept;

/// Registers `asset_create <kind> <path>`, which creates an asset at its
/// path in the project as the Create menu does and returns that path with
/// the extension it was given. False when the console refuses it, as it
/// does a repeated registration. Main thread.
bool register_asset_create_command() noexcept;

} // namespace engine::editor
