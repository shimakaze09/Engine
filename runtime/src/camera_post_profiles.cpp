// Implements the camera Post Profile runtime declared in
// camera_post_profiles.h.

#include "engine/runtime/camera_post_profiles.h"

#include <cstdio>

#include "engine/content/asset_identity.h"
#include "engine/core/cvar.h"
#include "engine/core/logging.h"
#include "engine/runtime/camera_manager.h"
#include "engine/runtime/post_volume.h"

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

/// One volume that weighs in on a view, in the order volumes apply.
struct WeighedVolume final {
  float priority = 0.0F;
  std::uint32_t entityIndex = 0U;
  float weight = 0.0F;
  core::AssetRef profile{};
};

bool applies_before(const WeighedVolume &a, const WeighedVolume &b) noexcept {
  return (a.priority != b.priority) ? (a.priority < b.priority)
                                    : (a.entityIndex < b.entityIndex);
}

/// What a view with no profile of its own is finished with: the cvars'
/// display transform and exposure, as the renderer reads them.
renderer::ViewPostSettings cvar_settings() noexcept {
  renderer::ViewPostSettings settings{};
  const int tonemap = core::cvar_get_int("r_tonemap_operator", 1);
  settings.tonemap = static_cast<renderer::TonemapOperator>(
      ((tonemap >= 0) &&
       (tonemap < static_cast<int>(renderer::kTonemapOperatorCount)))
          ? tonemap
          : 1);
  settings.exposure = core::cvar_get_float("r_exposure", 1.0F);
  return settings;
}

/// The World's volumes that give `position` a weight, in the order they
/// apply; how many through `count`.
void weigh_volumes(const World &world, const math::Vec3 &position,
                   WeighedVolume *out, std::size_t *count) noexcept {
  *count = 0U;
  world.for_each<PostVolumeComponent>([&](Entity entity,
                                          const PostVolumeComponent &volume) {
    const WorldTransform *placed = world.get_world_transform_read_ptr(entity);
    const float weight =
        (placed != nullptr)
            ? post_volume_weight(volume, placed->matrix, position)
            : (volume.global ? volume.weight : 0.0F);
    if ((weight <= 0.0F) || !core::asset_ref_is_valid(volume.profileRef) ||
        (*count >= World::kMaxPostVolumeComponents)) {
      return;
    }
    WeighedVolume next{volume.priority, entity.index, weight,
                       volume.profileRef};
    std::size_t at = *count;
    while ((at > 0U) && applies_before(next, out[at - 1U])) {
      out[at] = out[at - 1U];
      --at;
    }
    out[at] = next;
    ++*count;
  });
}

/// A loaded profile's settings, with its LUT texture.
renderer::ViewPostSettings settings_of(const PostProfile &profile,
                                       renderer::TextureHandle lut) noexcept {
  renderer::ViewPostSettings settings{};
  settings.tonemap = profile.tonemap;
  settings.exposure = profile.exposure;
  settings.gradingLut = lut;
  settings.gradingStrength = profile.gradingStrength;
  settings.depthOfField = profile.depthOfField;
  settings.motionBlur = profile.motionBlur;
  return settings;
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
  // What the view last showed may hold a LUT released above.
  m_lastCamera = kInvalidEntity;
  m_handingOver = false;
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
  m_settings = settings_of(entry->profile, entry->lut);
  return &m_settings;
}

const renderer::ViewPostSettings *
CameraPostProfiles::game_view_settings(
    const World &world, const content::AssetCatalog *catalog) noexcept {
  const CameraEntry *active = world.camera_manager().active_camera();
  if (active == nullptr) {
    return nullptr;
  }
  return ease_hand_over(
      *active,
      apply_volumes(world, catalog, active->position,
                    settings_for(world, catalog, active->ownerEntity)));
}

const renderer::ViewPostSettings *CameraPostProfiles::ease_hand_over(
    const CameraEntry &active,
    const renderer::ViewPostSettings *finished) noexcept {
  const renderer::ViewPostSettings target =
      (finished != nullptr) ? *finished : cvar_settings();
  if ((m_lastCamera != kInvalidEntity) &&
      (active.ownerEntity != m_lastCamera)) {
    m_handOverFrom = m_lastShown;
    m_handingOver = true;
  }
  m_lastCamera = active.ownerEntity;
  if (!m_handingOver || (active.blendWeight >= 1.0F)) {
    m_handingOver = false;
    m_lastShown = target;
    return finished;
  }
  m_handOver = blend_view_post(m_handOverFrom, target, active.blendWeight);
  m_lastShown = m_handOver;
  return &m_handOver;
}

const renderer::ViewPostSettings *CameraPostProfiles::apply_volumes(
    const World &world, const content::AssetCatalog *catalog,
    const math::Vec3 &position,
    const renderer::ViewPostSettings *camera) noexcept {
  WeighedVolume volumes[World::kMaxPostVolumeComponents]{};
  std::size_t count = 0U;
  weigh_volumes(world, position, volumes, &count);
  renderer::ViewPostSettings blended =
      (camera != nullptr) ? *camera : cvar_settings();
  bool weighed = false;
  for (std::size_t i = 0U; i < count; ++i) {
    const LoadedProfile *entry = acquire(catalog, volumes[i].profile);
    if ((entry != nullptr) && !entry->failed) {
      blended = blend_view_post(
          blended, settings_of(entry->profile, entry->lut), volumes[i].weight);
      weighed = true;
    }
  }
  if (!weighed) {
    return camera;
  }
  m_blended = blended;
  return &m_blended;
}

} // namespace engine::runtime
