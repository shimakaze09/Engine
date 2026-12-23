// Declares what the suites of a mount walked again share (#1637): a folder of
// files with identities, mounted and walked into an asset catalog, the changes
// a file manager makes to it, and what the catalog and the next walk say of
// them.

#pragma once

#include <algorithm>
#include <cstring>
#include <filesystem>
#include <fstream>
#include <memory>
#include <new>
#include <string>
#include <system_error>
#include <vector>

#include "../test_harness.h"
#include "engine/content/asset_catalog.h"
#include "engine/content/asset_identity.h"
#include "engine/content/asset_sidecar.h"
#include "engine/core/logging.h"

namespace engine::tests::walked_mount {

namespace ct = engine::content;
namespace fs = std::filesystem;

inline TestContext g_tests;

/// The folder that is mounted, one of its own for each suite.
inline const char *g_root = "";
inline constexpr const char *kPrefix = "kit";

inline bool write_file(const fs::path &path, const char *text) {
  std::error_code ec{};
  fs::create_directories(path.parent_path(), ec);
  std::ofstream out(path, std::ios::binary);
  out << text;
  return out.good();
}

/// Gives the file at `path` a sidecar with a new identity and returns it.
inline ct::AssetGuid identify(const fs::path &path) {
  ct::AssetSidecar sidecar{};
  sidecar.guid = ct::generate_asset_guid();
  return ct::write_asset_sidecar(path.string().c_str(), sidecar)
             ? sidecar.guid
             : ct::kNilAssetGuid;
}

/// Moves a file and its sidecar on disk, as a file manager would.
inline bool move_with_sidecar(const fs::path &from, const fs::path &to) {
  std::error_code ec{};
  fs::create_directories(to.parent_path(), ec);
  fs::rename(from, to, ec);
  if (ec) {
    return false;
  }
  fs::rename(from.string() + ".meta", to.string() + ".meta", ec);
  return !ec;
}

inline bool remove_with_sidecar(const fs::path &path) {
  std::error_code ec{};
  return fs::remove(path, ec) && fs::remove(path.string() + ".meta", ec);
}

/// Counts the log's errors while it lives, and all it tells an author, which
/// is every line but the engine's own bookkeeping.
struct ErrorCount final {
  int errors = 0;
  int told = 0;

  ErrorCount() {
    static_cast<void>(engine::core::log_register_sink(&count, this));
  }
  ErrorCount(const ErrorCount &) = delete;
  ErrorCount &operator=(const ErrorCount &) = delete;
  ~ErrorCount() { engine::core::log_unregister_sink(&count, this); }

private:
  static void count(engine::core::LogLevel level, const char *, const char *,
                    void *userData) noexcept {
    auto *self = static_cast<ErrorCount *>(userData);
    self->errors += (level == engine::core::LogLevel::Error) ? 1 : 0;
    self->told += (level != engine::core::LogLevel::Trace) ? 1 : 0;
  }
};

/// A mount of its own folder, walked once: textures/coin.png and
/// textures/gem.png, both identified.
struct WalkedMount final {
  fs::path root{g_root};
  std::unique_ptr<ct::AssetCatalog> store{new (std::nothrow)
                                              ct::AssetCatalog()};
  ct::AssetGuid coinGuid{};
  ct::AssetGuid gemGuid{};
  ct::AssetId coin = ct::kInvalidAssetId;
  ct::AssetId gem = ct::kInvalidAssetId;
  bool ready = false;

  WalkedMount() {
    std::error_code ec{};
    fs::remove_all(root, ec);
    if ((store == nullptr) || !write_file(coin_path(), "coin") ||
        !write_file(gem_path(), "gem")) {
      return;
    }
    coinGuid = identify(coin_path());
    gemGuid = identify(gem_path());
    const ct::MountRegistration first = walk();
    coin = ct::asset_id_for_path(store.get(), "kit/textures/coin.png");
    gem = ct::asset_id_for_path(store.get(), "kit/textures/gem.png");
    ready = first.ok && (first.registered == 2U);
  }
  WalkedMount(const WalkedMount &) = delete;
  WalkedMount &operator=(const WalkedMount &) = delete;
  ~WalkedMount() {
    std::error_code ec{};
    fs::remove_all(root, ec);
  }

  fs::path coin_path() const { return root / "textures" / "coin.png"; }
  fs::path gem_path() const { return root / "textures" / "gem.png"; }

  ct::MountRegistration
  walk(std::vector<ct::RelocatedAsset> *relocated = nullptr,
       bool identified = false) const {
    return ct::register_mounted_assets(
        store.get(), kPrefix, g_root,
        ct::MountWalk{.identified = identified, .relocated = relocated});
  }

  /// The record `guid` finds, as a saved reference would find it.
  const ct::AssetMetadata *find(const ct::AssetGuid &guid) const {
    return ct::find_asset_metadata_by_ref(store.get(),
                                          ct::asset_ref_primary(guid));
  }
};

inline bool is_at(const ct::AssetMetadata *record, ct::AssetId id,
                  const char *path) {
  return (record != nullptr) && (record->assetId == id) &&
         (std::strcmp(record->filePath.data(), path) == 0);
}

/// The move `relocated` lists of the record `id`; one from nowhere when it
/// lists none, or more than one.
inline ct::RelocatedAsset
move_of(const std::vector<ct::RelocatedAsset> &relocated, ct::AssetId id) {
  const auto of_id = [id](const ct::RelocatedAsset &move) {
    return move.id == id;
  };
  return (std::count_if(relocated.begin(), relocated.end(), of_id) == 1)
             ? *std::find_if(relocated.begin(), relocated.end(), of_id)
             : ct::RelocatedAsset{};
}

inline bool says(const ct::RelocatedAsset &move, const char *from,
                 const char *to, bool replaced) {
  return (move.from == from) && (move.to == to) && (move.replaced == replaced);
}

} // namespace engine::tests::walked_mount
