// Lists the assets that depend directly on one, for the suites that check
// which edges a load or a re-index left in the catalog. The product never
// asks for the list: it tells dependents of a change and lets each act.

#pragma once

#include <cstddef>

#include "engine/content/asset_catalog.h"

namespace engine::tests {

/// Copies up to maxIds ids of the catalogued assets that depend directly on
/// `id` into outIds and returns how many there are, which may exceed maxIds.
inline std::size_t find_asset_dependents(
    const engine::content::AssetCatalog *catalog, engine::content::AssetId id,
    engine::content::AssetId *outIds, std::size_t maxIds) noexcept {
  struct Direct final {
    engine::content::AssetId changed;
    engine::content::AssetId *ids;
    std::size_t capacity;
    std::size_t count;
  };
  Direct direct{id, outIds, (outIds != nullptr) ? maxIds : 0U, 0U};
  static_cast<void>(engine::content::notify_asset_changed(
      catalog, id,
      [](engine::content::AssetId dependent, engine::content::AssetId cause,
         void *userData) noexcept {
        auto *const taken = static_cast<Direct *>(userData);
        if (cause != taken->changed) {
          return;
        }
        if (taken->count < taken->capacity) {
          taken->ids[taken->count] = dependent;
        }
        ++taken->count;
      },
      &direct));
  return direct.count;
}

} // namespace engine::tests
