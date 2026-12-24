// Implements the Assets panel's import-settings cache over the authored
// sidecar reader and writer in content, so the panel and the cook agree
// on where settings live by construction rather than by convention.

#include "editor_import_settings.h"

#include <cstring>

#include "engine/content/asset_identity.h"
#include "engine/content/asset_sidecar.h"
#include "engine/core/test_counter.h"
#include "engine/core/vfs.h"

#if defined(ENGINE_TEST_HOOKS)
#include "editor_import_settings_test_hooks.h"
#endif

namespace engine::editor {

namespace {

/// The last asset read, its document, and how often one was read: once a
/// selection, never once a frame.
struct ImportSettingsCache final {
  char assetPath[1024] = {};
  ImportSettingsDocument document{};
  bool valid = false;
  core::TestCounter reads{};
};

ImportSettingsCache g_cache{};

/// Maps a sidecar read outcome onto the panel's document state.
ImportSettingsDocument::State
state_for(content::SidecarReadResult result) noexcept {
  switch (result) {
  case content::SidecarReadResult::Ok:
    return ImportSettingsDocument::State::Valid;
  case content::SidecarReadResult::Absent:
    return ImportSettingsDocument::State::Missing;
  case content::SidecarReadResult::Unreadable:
    return ImportSettingsDocument::State::Unreadable;
  case content::SidecarReadResult::Malformed:
    return ImportSettingsDocument::State::Malformed;
  }
  return ImportSettingsDocument::State::Malformed;
}

void read_into_cache(const char *assetPath) noexcept {
  g_cache.reads.count();
  g_cache.document = ImportSettingsDocument{};

  content::AssetSidecar sidecar{};
  const content::SidecarReadResult result =
      content::read_asset_sidecar(assetPath, &sidecar);
  g_cache.document.state = state_for(result);
  if (result != content::SidecarReadResult::Ok) {
    return;
  }
  g_cache.document.hasSettings = sidecar.hasMeshImport;
  g_cache.document.settings = sidecar.meshImport;
  g_cache.document.hasTextureSettings = sidecar.hasTextureImport;
  g_cache.document.textureSettings = sidecar.textureImport;
  g_cache.document.hasAudioSettings = sidecar.hasAudioImport;
  g_cache.document.audioSettings = sidecar.audioImport;
  g_cache.document.folder = sidecar.folder;
  if (!sidecar.folder) {
    g_cache.document.resolvedReadable =
        content::resolve_import_settings(assetPath, &g_cache.document.resolved);
  }
}

} // namespace

const ImportSettingsDocument *
import_settings_for_asset(const char *assetPath) noexcept {
  if ((assetPath == nullptr) || (assetPath[0] == '\0')) {
    return nullptr;
  }
  const std::size_t length = std::strlen(assetPath);
  if (length >= sizeof(g_cache.assetPath)) {
    return nullptr;
  }

  if (g_cache.valid && (std::strcmp(g_cache.assetPath, assetPath) == 0)) {
    return &g_cache.document;
  }

  std::memcpy(g_cache.assetPath, assetPath, length + 1U);
  read_into_cache(assetPath);
  g_cache.valid = true;
  return &g_cache.document;
}

namespace {

/// Reads the asset's sidecar, lets `apply` set its settings, and writes it
/// back. Read first, so the write carries the asset's existing identity
/// forward. A sidecar that is absent or will not read is left alone:
/// minting one here would give the asset an identity nobody imported, and
/// overwriting one would replace an identity references point at.
template <typename Apply>
bool rewrite_sidecar_settings(const char *assetPath, Apply apply) noexcept {
  if ((assetPath == nullptr) || (assetPath[0] == '\0')) {
    return false;
  }
  content::AssetSidecar sidecar{};
  if (content::read_asset_sidecar(assetPath, &sidecar) !=
      content::SidecarReadResult::Ok) {
    invalidate_import_settings_cache();
    return false;
  }
  apply(&sidecar);
  const bool written = content::write_asset_sidecar(assetPath, sidecar);
  // Whether or not the write landed, the next frame re-reads the sidecar
  // as it is on disk.
  invalidate_import_settings_cache();
  return written;
}

} // namespace

bool save_import_settings(
    const char *assetPath,
    const content::MeshImportSettings &settings) noexcept {
  return rewrite_sidecar_settings(
      assetPath, [&settings](content::AssetSidecar *sidecar) noexcept {
        sidecar->hasMeshImport = true;
        sidecar->meshImport = settings;
      });
}

bool save_import_settings(
    const char *assetPath,
    const content::TextureImportSettings &settings) noexcept {
  return rewrite_sidecar_settings(
      assetPath, [&settings](content::AssetSidecar *sidecar) noexcept {
        sidecar->hasTextureImport = true;
        sidecar->textureImport = settings;
      });
}

bool save_import_settings(
    const char *assetPath,
    const content::AudioImportSettings &settings) noexcept {
  return rewrite_sidecar_settings(
      assetPath, [&settings](content::AssetSidecar *sidecar) noexcept {
        sidecar->hasAudioImport = true;
        sidecar->audioImport = settings;
      });
}

bool clear_import_settings(const char *path,
                           content::ImportSettingsKind kind) noexcept {
  return rewrite_sidecar_settings(
      path, [kind](content::AssetSidecar *sidecar) noexcept {
        switch (kind) {
        case content::ImportSettingsKind::Mesh:
          sidecar->hasMeshImport = false;
          sidecar->meshImport = content::MeshImportSettings{};
          break;
        case content::ImportSettingsKind::Texture:
          sidecar->hasTextureImport = false;
          sidecar->textureImport = content::TextureImportSettings{};
          break;
        case content::ImportSettingsKind::Audio:
          sidecar->hasAudioImport = false;
          sidecar->audioImport = content::AudioImportSettings{};
          break;
        case content::ImportSettingsKind::None:
          break;
        }
      });
}

bool give_folder_import_settings(const char *folderPath) noexcept {
  invalidate_import_settings_cache();
  if ((folderPath == nullptr) || (folderPath[0] == '\0') ||
      !core::os_directory_exists(folderPath)) {
    return false;
  }
  content::AssetSidecar existing{};
  if (content::read_asset_sidecar(folderPath, &existing) !=
      content::SidecarReadResult::Absent) {
    return false;
  }
  content::AssetSidecar sidecar{};
  sidecar.guid = content::generate_asset_guid();
  sidecar.folder = true;
  return content::asset_guid_is_valid(sidecar.guid) &&
         content::write_asset_sidecar(folderPath, sidecar);
}

void invalidate_import_settings_cache() noexcept { g_cache.valid = false; }

#if defined(ENGINE_TEST_HOOKS)
std::uint64_t import_settings_read_count() noexcept {
  return g_cache.reads.total();
}
#endif

} // namespace engine::editor
