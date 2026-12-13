// Implements the camera Post Profile runtime declared in
// camera_post_profiles.h.

#include "engine/runtime/camera_post_profiles.h"

#include <cstdio>

#include "engine/content/asset_identity.h"
#include "engine/core/logging.h"
#include "engine/runtime/camera_manager.h"

namespace engine::runtime {

namespace {

/// Reports, once per profile, why a camera's view finishes without it.
void report_profile(const core::AssetRef &ref, const char *path,
                    const char *why) noexcept {
  char text[content::kAssetRefTextLength + 1U] = {};
  static_cast<void>(content::format_asset_ref(ref, text, sizeof(text)));
  char message[512] = {};
  std::snprintf(message, sizeof(message), "post profile %s ('%s'): %s", text,
                (path != nullptr) ? path : "", why);
  core::log_message(core::LogLevel::Warning, "renderer", message);
}

/// The catalogued asset `ref` names, when it is one of `type`.
const content::AssetMetadata *find_typed(const content::AssetCatalog *catalog,
                                         const core::AssetRef &ref,
                                         content::AssetTypeTag type) noexcept {
  const content::AssetMetadata *metadata =
      (catalog != nullptr) ? content::find_asset_metadata_by_ref(catalog, ref)
                           : nullptr;
  return ((metadata != nullptr) && (metadata->typeTag == type)) ? metadata
                                                                : nullptr;
}

} // namespace

CameraPostProfiles::~CameraPostProfiles() noexcept { clear(); }

void CameraPostProfiles::clear() noexcept {
  for (LoadedProfile &entry : m_profiles) {
    if ((entry.lut != renderer::kInvalidTextureHandle) &&
        (m_textures.release != nullptr)) {
      m_textures.release(entry.lut, m_textures.userData);
    }
    entry = LoadedProfile{};
  }
  m_fullReported = false;
}

const PostProfile *
CameraPostProfiles::profile_of(const core::AssetRef &ref) const noexcept {
  for (const LoadedProfile &entry : m_profiles) {
    if (entry.used && (entry.ref == ref)) {
      return entry.failed ? nullptr : &entry.profile;
    }
  }
  return nullptr;
}

void CameraPostProfiles::load_lut(const content::AssetCatalog *catalog,
                                  LoadedProfile &entry) noexcept {
  if (!core::asset_ref_is_valid(entry.profile.gradingLut) || (m_textures.load == nullptr)) {
    return;
  }
  const content::AssetMetadata *lut = find_typed(
      catalog, entry.profile.gradingLut, content::AssetTypeTag::Texture);
  entry.lut = (lut != nullptr)
                  ? m_textures.load(lut->filePath.data(), m_textures.userData)
                  : renderer::kInvalidTextureHandle;
  if (entry.lut == renderer::kInvalidTextureHandle) {
    report_profile(entry.ref, nullptr,
                   "its grading LUT names no texture that loads; the view "
                   "is not graded");
  }
}

void CameraPostProfiles::load(const content::AssetCatalog *catalog,
                              LoadedProfile &entry) noexcept {
  const content::AssetMetadata *metadata =
      find_typed(catalog, entry.ref, content::AssetTypeTag::PostProfile);
  if (metadata == nullptr) {
    entry.failed = true;
    report_profile(entry.ref, nullptr,
                   "it names no catalogued Post Profile; the view finishes "
                   "with the cvars");
    return;
  }
  if (!load_post_profile(metadata->filePath.data(), &entry.profile)) {
    entry.failed = true;
    report_profile(entry.ref, metadata->filePath.data(),
                   "it does not load; the view finishes with the cvars");
    return;
  }
  load_lut(catalog, entry);
}

const CameraPostProfiles::LoadedProfile *
CameraPostProfiles::acquire(const content::AssetCatalog *catalog,
                            const core::AssetRef &ref) noexcept {
  LoadedProfile *free = nullptr;
  for (LoadedProfile &entry : m_profiles) {
    if (entry.used && (entry.ref == ref)) {
      return &entry;
    }
    free = ((free == nullptr) && !entry.used) ? &entry : free;
  }
  if (free == nullptr) {
    if (!m_fullReported) {
      report_profile(ref, nullptr,
                     "too many profiles are in use at once; the view "
                     "finishes with the cvars");
      m_fullReported = true;
    }
    return nullptr;
  }
  free->ref = ref;
  free->used = true;
  load(catalog, *free);
  return free;
}

const renderer::ViewPostSettings *
CameraPostProfiles::settings_for(const World &world,
                                 const content::AssetCatalog *catalog,
                                 Entity camera) noexcept {
  if (world.content_epoch() != m_contentEpoch) {
    clear();
    m_contentEpoch = world.content_epoch();
  }
  CameraComponent component{};
  if (!world.get_camera_component(camera, &component) ||
      !core::asset_ref_is_valid(component.postProfileRef)) {
    return nullptr;
  }
  const LoadedProfile *entry = acquire(catalog, component.postProfileRef);
  if ((entry == nullptr) || entry->failed) {
    return nullptr;
  }
  m_settings.tonemap = entry->profile.tonemap;
  m_settings.exposure = entry->profile.exposure;
  m_settings.gradingLut = entry->lut;
  m_settings.gradingStrength = entry->profile.gradingStrength;
  m_settings.depthOfField = entry->profile.depthOfField;
  m_settings.motionBlur = entry->profile.motionBlur;
  return &m_settings;
}

const renderer::ViewPostSettings *
CameraPostProfiles::game_view_settings(
    const World &world, const content::AssetCatalog *catalog) noexcept {
  const CameraEntry *active = world.camera_manager().active_camera();
  return (active != nullptr) ? settings_for(world, catalog, active->ownerEntity)
                             : nullptr;
}

} // namespace engine::runtime
