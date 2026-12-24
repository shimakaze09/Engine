// Verifies the Assets panel's per-frame disk work is gone (#528): the
// import-settings sidecar is read once per selection change (and once
// more after an explicit invalidation), its fields parse exactly, a
// missing sidecar is a cached answer too, and a thumbnail that cannot be
// produced is remembered instead of being opened again on every frame.
//
// Also pins folder settings: a folder's own blocks, the settings an asset
// inherits from it, an override and a revert.
//
// Also pins where the panel writes: the authored ".meta" beside the
// source, which is the file the cook reads. Writing the cooked record
// instead would let an author change a setting and watch the next cook
// ignore it.

#include "editor_import_settings.h"
#include "editor_import_settings_test_hooks.h"
#include "editor_session.h"

#include "engine/content/asset_sidecar.h"
#include "engine/core/logging.h"

#include <cstdio>
#include <cstring>
#include <filesystem>
#include <string>
#include <system_error>

namespace {

int g_failures = 0;

#define CHECK(cond, msg)                                                     \
  do {                                                                       \
    if (!(cond)) {                                                           \
      std::fprintf(stderr, "FAIL: %s (line %d)\n", (msg), __LINE__);         \
      ++g_failures;                                                          \
    }                                                                        \
  } while (false)

bool write_file(const std::string &path, const char *text) {
  std::FILE *file = nullptr;
#ifdef _WIN32
  if (fopen_s(&file, path.c_str(), "wb") != 0) {
    file = nullptr;
  }
#else
  file = std::fopen(path.c_str(), "wb");
#endif
  if (file == nullptr) {
    return false;
  }
  const std::size_t len = std::strlen(text);
  const bool ok = std::fwrite(text, 1U, len, file) == len;
  std::fclose(file);
  return ok;
}

} // namespace

/// Runs this executable or test program.
int main() {
  using engine::editor::ImportSettingsDocument;
  const std::string dir = "editor_import_settings_test_dir";
  std::error_code ec{};
  std::filesystem::remove_all(dir, ec);
  std::filesystem::create_directories(dir, ec);
  // A mesh SOURCE, because that is where authored settings live.
  const std::string mesh = dir + "/thing.gltf";
  const std::string other = dir + "/other.gltf";
  CHECK(write_file(mesh, "not a real glTF"), "asset written");
  CHECK(write_file(mesh + ".meta",
                   "{\"schemaVersion\":1,"
                   "\"guid\":\"3d9f0a11-7c62-4b8e-9a05-1f2e3d4c5b6a\","
                   "\"importSettings\":{\"meshIndex\":2,"
                   "\"primitiveIndex\":3,\"scaleFactor\":0.5,\"upAxis\":2,"
                   "\"generateNormals\":true}}"),
        "sidecar written");

  const std::uint64_t reads0 = engine::editor::import_settings_read_count();
  const ImportSettingsDocument *doc =
      engine::editor::import_settings_for_asset(mesh.c_str());
  CHECK(doc != nullptr, "document returned");
  CHECK(engine::editor::import_settings_read_count() == reads0 + 1U,
        "first selection reads the sidecar once");
  if (doc != nullptr) {
    CHECK(doc->state == ImportSettingsDocument::State::Valid, "sidecar valid");
    CHECK(doc->hasSettings, "the source carries settings");
    CHECK((doc->settings.meshIndex == 2) &&
              (doc->settings.primitiveIndex == 3) &&
              (doc->settings.scaleFactor == 0.5F) &&
              (doc->settings.upAxis == 2) && doc->settings.generateNormals,
          "fields parse exactly");
  }

  // The same selection drawn again: no read.
  for (int frame = 0; frame < 5; ++frame) {
    static_cast<void>(engine::editor::import_settings_for_asset(mesh.c_str()));
  }
  CHECK(engine::editor::import_settings_read_count() == reads0 + 1U,
        "redrawing the same selection reads nothing");

  // Another selection, missing sidecar: one read, cached as missing.
  doc = engine::editor::import_settings_for_asset(other.c_str());
  CHECK((doc != nullptr) &&
            (doc->state == ImportSettingsDocument::State::Missing),
        "missing sidecar is reported");
  static_cast<void>(engine::editor::import_settings_for_asset(other.c_str()));
  CHECK(engine::editor::import_settings_read_count() == reads0 + 2U,
        "a missing sidecar is read once per selection too");

  // Back, then invalidated: one read each.
  static_cast<void>(engine::editor::import_settings_for_asset(mesh.c_str()));
  CHECK(engine::editor::import_settings_read_count() == reads0 + 3U,
        "changing selection back reads once");
  engine::editor::invalidate_import_settings_cache();
  static_cast<void>(engine::editor::import_settings_for_asset(mesh.c_str()));
  CHECK(engine::editor::import_settings_read_count() == reads0 + 4U,
        "invalidation forces exactly one re-read");
  CHECK(engine::editor::import_settings_for_asset("") == nullptr,
        "an empty path has no document");

  // The panel's write lands in the authored sidecar, keeps the identity
  // the asset already had, and is what a reader sees next.
  engine::content::AssetSidecar before{};
  CHECK(engine::content::read_asset_sidecar(mesh.c_str(), &before) ==
            engine::content::SidecarReadResult::Ok,
        "the source has an identity before the edit");
  engine::content::MeshImportSettings edited{};
  edited.meshIndex = 7;
  edited.primitiveIndex = 1;
  edited.scaleFactor = 2.5F;
  edited.upAxis = 0;
  edited.generateNormals = false;
  CHECK(engine::editor::save_import_settings(mesh.c_str(), edited),
        "the panel writes the edited settings");
  engine::content::AssetSidecar after{};
  CHECK(engine::content::read_asset_sidecar(mesh.c_str(), &after) ==
            engine::content::SidecarReadResult::Ok,
        "the sidecar still reads after the write");
  CHECK(after.guid == before.guid,
        "editing settings does not change the asset's identity");
  CHECK(after.hasMeshImport && (after.meshImport == edited),
        "the cook reads back exactly what the panel wrote");
  CHECK(!std::filesystem::exists(mesh + ".cookmeta"),
        "the panel never writes authored settings to the cooked record");

  // An asset with no sidecar is never given one by an edit: that would
  // hand it an identity nobody imported.
  CHECK(!engine::editor::save_import_settings(other.c_str(), edited),
        "settings cannot be saved onto an asset with no identity");
  CHECK(!std::filesystem::exists(other + ".meta"),
        "the refused save left no sidecar behind");

  // A texture source's settings go in the same block, as texture settings:
  // the panel reads them, writes them back, and mesh settings on a texture
  // are refused with the file left as it was.
  {
    const std::string texture = dir + "/brick.png";
    CHECK(write_file(texture, "not a real PNG") &&
              write_file(texture + ".meta",
                         "{\"schemaVersion\":1,"
                         "\"guid\":\"4e0a1b22-8d73-4c9f-8b16-203e4d5c6b7a\","
                         "\"importSettings\":{\"filter\":\"nearest\"}}"),
          "a texture with settings written");
    engine::editor::invalidate_import_settings_cache();
    const ImportSettingsDocument *textureDoc =
        engine::editor::import_settings_for_asset(texture.c_str());
    CHECK((textureDoc != nullptr) &&
              (textureDoc->state == ImportSettingsDocument::State::Valid) &&
              textureDoc->hasTextureSettings && !textureDoc->hasSettings &&
              (textureDoc->textureSettings.filter ==
               engine::content::TextureFilterSetting::Nearest) &&
              textureDoc->textureSettings.generateMips,
          "the panel reads a texture's settings as texture settings");
    engine::content::TextureImportSettings textureEdit{};
    textureEdit.colorSpace = engine::content::TextureColorSpaceSetting::Srgb;
    textureEdit.wrap = engine::content::TextureWrapSetting::Clamp;
    engine::content::AssetSidecar textureAfter{};
    CHECK(engine::editor::save_import_settings(texture.c_str(), textureEdit) &&
              (engine::content::read_asset_sidecar(texture.c_str(),
                                                   &textureAfter) ==
               engine::content::SidecarReadResult::Ok) &&
              textureAfter.hasTextureImport &&
              (textureAfter.textureImport == textureEdit),
          "the loader reads back exactly what the panel wrote");
    CHECK(!engine::editor::save_import_settings(texture.c_str(), edited),
          "mesh settings are refused on a texture");
    engine::content::AssetSidecar kept{};
    CHECK((engine::content::read_asset_sidecar(texture.c_str(), &kept) ==
           engine::content::SidecarReadResult::Ok) &&
              !kept.hasMeshImport && (kept.textureImport == textureEdit),
          "the refused save left the texture's settings as they were");
  }

  // A sound source's settings are its own block too: read, written back,
  // and refused as texture settings.
  {
    const std::string sound = dir + "/step.wav";
    CHECK(write_file(sound, "not a real WAV") &&
              write_file(sound + ".meta",
                         "{\"schemaVersion\":1,"
                         "\"guid\":\"5f1b2c33-9e84-4d0a-8c27-314f5e6d7c8b\","
                         "\"importSettings\":{\"forceMono\":true}}"),
          "a sound with settings written");
    engine::editor::invalidate_import_settings_cache();
    const ImportSettingsDocument *soundDoc =
        engine::editor::import_settings_for_asset(sound.c_str());
    CHECK((soundDoc != nullptr) &&
              (soundDoc->state == ImportSettingsDocument::State::Valid) &&
              soundDoc->hasAudioSettings && !soundDoc->hasTextureSettings &&
              soundDoc->audioSettings.forceMono &&
              (soundDoc->audioSettings.sampleRate == 0U),
          "the panel reads a sound's settings as audio settings");
    engine::content::AudioImportSettings soundEdit{};
    soundEdit.sampleRate = 22050U;
    engine::content::AssetSidecar soundAfter{};
    CHECK(
        engine::editor::save_import_settings(sound.c_str(), soundEdit) &&
            (engine::content::read_asset_sidecar(sound.c_str(), &soundAfter) ==
             engine::content::SidecarReadResult::Ok) &&
            soundAfter.hasAudioImport && (soundAfter.audioImport == soundEdit),
        "the decoder reads back exactly what the panel wrote");
    CHECK(!engine::editor::save_import_settings(
              sound.c_str(), engine::content::TextureImportSettings{}),
          "texture settings are refused on a sound");
    engine::content::AssetSidecar kept{};
    CHECK((engine::content::read_asset_sidecar(sound.c_str(), &kept) ==
           engine::content::SidecarReadResult::Ok) &&
              !kept.hasTextureImport && (kept.audioImport == soundEdit),
          "the refused save left the sound's settings as they were");
  }

  // A folder is given a sidecar of its own on request, sets a type's
  // block for the assets below it, and an asset there shows the block it
  // inherits until an edit gives it its own; reverting drops that again.
  {
    const std::string folder = dir + "/ui";
    std::error_code folderEc{};
    std::filesystem::create_directories(folder, folderEc);
    CHECK(engine::editor::give_folder_import_settings(folder.c_str()) &&
              !engine::editor::give_folder_import_settings(folder.c_str()),
          "a folder is given a sidecar once");
    engine::content::TextureImportSettings folderTexture{};
    folderTexture.filter = engine::content::TextureFilterSetting::Nearest;
    CHECK(engine::editor::save_import_settings(folder.c_str(), folderTexture),
          "the folder sets texture settings");
    const ImportSettingsDocument *folderDoc =
        engine::editor::import_settings_for_asset(folder.c_str());
    CHECK((folderDoc != nullptr) && folderDoc->folder &&
              folderDoc->hasTextureSettings && !folderDoc->hasSettings &&
              (folderDoc->textureSettings == folderTexture),
          "the panel reads the folder's own blocks");

    const std::string icon = folder + "/icon.png";
    CHECK(write_file(icon, "not a real PNG") &&
              write_file(icon + ".meta",
                         "{\"schemaVersion\":1,"
                         "\"guid\":\"6a2c3d44-0f95-4e1b-9d38-425a6f7e8d9c\"}"),
          "an image with an identity and no settings");
    const ImportSettingsDocument *iconDoc =
        engine::editor::import_settings_for_asset(icon.c_str());
    CHECK((iconDoc != nullptr) && iconDoc->resolvedReadable &&
              (iconDoc->resolved.origin ==
               engine::content::ImportSettingsOrigin::Folder) &&
              (iconDoc->resolved.texture == folderTexture) &&
              (std::strcmp(iconDoc->resolved.folder, folder.c_str()) == 0),
          "the image shows the settings it inherits and from where");

    engine::content::TextureImportSettings own{};
    own.wrap = engine::content::TextureWrapSetting::Clamp;
    CHECK(engine::editor::save_import_settings(icon.c_str(), own), "an edit");
    iconDoc = engine::editor::import_settings_for_asset(icon.c_str());
    CHECK((iconDoc != nullptr) &&
              (iconDoc->resolved.origin ==
               engine::content::ImportSettingsOrigin::Asset) &&
              (iconDoc->resolved.texture == own),
          "an edit gives the image its own block, whole");

    CHECK(engine::editor::clear_import_settings(
              icon.c_str(), engine::content::ImportSettingsKind::Texture),
          "revert to inherited");
    iconDoc = engine::editor::import_settings_for_asset(icon.c_str());
    CHECK((iconDoc != nullptr) && !iconDoc->hasTextureSettings &&
              (iconDoc->resolved.origin ==
               engine::content::ImportSettingsOrigin::Folder) &&
              (iconDoc->resolved.texture == folderTexture),
          "reverting drops the image's block and it inherits again");

    CHECK(engine::editor::clear_import_settings(
              folder.c_str(), engine::content::ImportSettingsKind::Texture),
          "the folder stops setting textures");
    iconDoc = engine::editor::import_settings_for_asset(icon.c_str());
    CHECK((iconDoc != nullptr) &&
              (iconDoc->resolved.origin ==
               engine::content::ImportSettingsOrigin::Defaults),
          "with no folder setting it, the image is at the defaults");
  }

  // Thumbnails are one level, sampled without mipmaps (#549). They used to
  // ask for a generated chain the bgfx backend leaves empty, then draw it
  // smaller than stored, which sampled the empty levels: black icons.
  {
    const unsigned char texel[4] = {255U, 0U, 0U, 255U};
    const engine::renderer::TextureDesc thumb =
        engine::editor::thumbnail_texture_desc(1, 1, texel);
    CHECK(thumb.mipLevels == 1, "a thumbnail has exactly one level");
    CHECK(thumb.filter == engine::renderer::TextureFilter::Linear,
          "a thumbnail is not sampled through a mip chain");
    CHECK(thumb.wrap == engine::renderer::TextureWrap::ClampEdge,
          "a thumbnail's edges do not bleed into each other");
    CHECK((thumb.format == engine::renderer::TextureFormat::RGBA8) &&
              (thumb.width == 1) && (thumb.height == 1) &&
              (thumb.pixels == texel),
          "the decoded pixels are what is uploaded");
  }

  // Thumbnails: a miss is remembered.
  engine::editor::clear_thumbnail_cache();
  const std::string noThumb = dir + "/no_thumbnail.mesh";
  static_cast<void>(engine::editor::load_thumbnail_texture(noThumb.c_str()));
  CHECK(engine::editor::editor_session().thumbnailCount == 1U,
        "a missing thumbnail leaves a negative cache entry");
  static_cast<void>(engine::editor::load_thumbnail_texture(noThumb.c_str()));
  CHECK(engine::editor::editor_session().thumbnailCount == 1U,
        "the negative entry answers the next frame");
  engine::editor::clear_thumbnail_cache();
  CHECK(engine::editor::editor_session().thumbnailCount == 0U,
        "clearing forgets the negative entry");

  std::filesystem::remove_all(dir, ec);
  if (g_failures != 0) {
    std::fprintf(stderr, "editor_import_settings_test: %d failure(s)\n",
                 g_failures);
    return 1;
  }
  std::puts("editor_import_settings_test passed");
  return 0;
}
