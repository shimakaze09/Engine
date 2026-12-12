// Declares the runtime side of a Camera's Post Profile: the first time a
// camera's view needs the profile it names, the profile is loaded through
// the asset catalog, with the grading LUT it names, and the camera's view
// is finished with it. The loaded profiles and their textures are runtime
// state held here, never in the component; a World whose contents are
// replaced starts over, so a scene load retries what failed before.

#pragma once

#include <cstddef>
#include <cstdint>

#include "engine/content/asset_catalog.h"
#include "engine/renderer/view_post.h"
#include "engine/runtime/post_profile.h"
#include "engine/runtime/texture_loader_hooks.h"
#include "engine/runtime/world.h"

namespace engine::runtime {

/// The Post Profiles cameras name, loaded on first use.
class CameraPostProfiles final {
public:
  /// Distinct profiles held at once; past it a camera's profile is
  /// reported once and its view finishes with the cvars.
  static constexpr std::size_t kMaxLoadedProfiles = 16U;

  explicit CameraPostProfiles(const TextureLoaderHooks &textures = {}) noexcept
      : m_textures(textures) {}
  ~CameraPostProfiles() noexcept;
  CameraPostProfiles(const CameraPostProfiles &) = delete;
  CameraPostProfiles &operator=(const CameraPostProfiles &) = delete;

  /// The finishing settings for `camera`'s view: those of the Post Profile
  /// its CameraComponent names, loaded through `catalog` the first time.
  /// Null when it has no CameraComponent, names no profile, or names one
  /// that is not catalogued, will not load or does not fit (each reported
  /// once) -- the view then finishes with the cvars. A LUT that will not
  /// load grades nothing; the rest of the profile still applies. The
  /// pointer is valid until the next call or clear(). Main thread.
  const renderer::ViewPostSettings *
  settings_for(const World &world, const content::AssetCatalog *catalog,
               Entity camera) noexcept;

  /// settings_for the camera the World's camera manager renders the game
  /// from (its highest-priority camera); null while it has none.
  const renderer::ViewPostSettings *
  game_view_settings(const World &world,
                     const content::AssetCatalog *catalog) noexcept;

  /// Releases every LUT texture and forgets every profile, so the next use
  /// loads each again. Call before the renderer shuts down.
  void clear() noexcept;

  /// The profile `ref` names as loaded, or null when it is not held or did
  /// not load.
  const PostProfile *profile_of(const core::AssetRef &ref) const noexcept;

private:
  struct LoadedProfile final {
    core::AssetRef ref{};
    PostProfile profile{};
    renderer::TextureHandle lut{};
    /// It did not load; it stays held so the failure is reported once.
    bool failed = false;
    bool used = false;
  };

  /// The held entry for `ref`, loading it first; null when the table is
  /// full.
  const LoadedProfile *acquire(const content::AssetCatalog *catalog,
                               const core::AssetRef &ref) noexcept;
  void load(const content::AssetCatalog *catalog,
            LoadedProfile &entry) noexcept;
  void load_lut(const content::AssetCatalog *catalog,
                LoadedProfile &entry) noexcept;

  LoadedProfile m_profiles[kMaxLoadedProfiles]{};
  TextureLoaderHooks m_textures{};
  renderer::ViewPostSettings m_settings{};
  std::uint32_t m_contentEpoch = 0U;
  bool m_fullReported = false;
};

} // namespace engine::runtime
