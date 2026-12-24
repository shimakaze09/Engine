// Compares the labels of two assets, for the suites that write a sidecar and
// read it back.

#pragma once

#include <cstddef>
#include <cstring>

#include "engine/content/asset_metadata.h"

namespace engine::tests {

/// Whether `a` and `b` hold the same labels, letter case included, in the
/// same order.
inline bool labels_equal(const engine::content::AssetLabels &a,
                         const engine::content::AssetLabels &b) noexcept {
  if (a.count != b.count) {
    return false;
  }
  for (std::size_t i = 0U; i < a.count; ++i) {
    if (std::strcmp(a.names[i].data(), b.names[i].data()) != 0) {
      return false;
    }
  }
  return true;
}

} // namespace engine::tests
