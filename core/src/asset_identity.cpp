// Implements the reporting order over the asset identity value types.
// Generation and the text forms live with content, which owns what a GUID
// means.

#include "engine/core/asset_identity.h"

namespace engine::core {

bool asset_guid_precedes(const AssetGuid &a, const AssetGuid &b) noexcept {
  if (a.high != b.high) {
    return a.high < b.high;
  }
  return a.low < b.low;
}

bool asset_ref_precedes(const AssetRef &a, const AssetRef &b) noexcept {
  return (a.guid == b.guid) ? (a.localId < b.localId)
                            : asset_guid_precedes(a.guid, b.guid);
}

} // namespace engine::core
