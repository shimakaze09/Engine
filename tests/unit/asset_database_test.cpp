// Verifies asset database test behavior for the Engine test suite.

#include <cstdio>
#include <cstring>
#include <memory>
#include <new>
#include <string>

#include "engine/content/asset_catalog.h"
#include "engine/renderer/asset_database.h"

namespace {

/// The engine asset catalog the material API resolves through; one per
/// run, cleared wherever the database is.
engine::content::AssetCatalog *g_catalog = nullptr;

bool open_file_for_write(const char *path, FILE **outFile) noexcept {
  if ((path == nullptr) || (outFile == nullptr)) {
    return false;
  }

  *outFile = nullptr;
#ifdef _WIN32
  return fopen_s(outFile, path, "wb") == 0;
#else
  *outFile = std::fopen(path, "wb");
  return *outFile != nullptr;
#endif
}

/// Writes temp file data.
bool write_temp_file(const char *path, const char *contents) {
  if ((path == nullptr) || (contents == nullptr)) {
    return false;
  }

  FILE *file = nullptr;
  if (!open_file_for_write(path, &file) || (file == nullptr)) {
    return false;
  }

  const std::size_t len = std::strlen(contents);
  const bool ok = (std::fwrite(contents, 1U, len, file) == len);
  std::fclose(file);
  return ok;
}

/// Verifies unregister_mesh_asset frees slots for reuse without breaking
/// probe chains (regression coverage for unbounded slot growth).
int verify_mesh_slot_reclamation() {
  using engine::content::AssetId;
  using engine::content::AssetState;
  using engine::renderer::AssetDatabase;
  using engine::renderer::MeshHandle;

  std::unique_ptr<AssetDatabase> database(new (std::nothrow) AssetDatabase());
  if (database == nullptr) {
    return 200;
  }
  engine::content::clear_asset_catalog(g_catalog);
  engine::renderer::clear_asset_database(database.get());
  engine::content::clear_asset_catalog(g_catalog);

  // Ids spaced exactly kMaxMeshAssets apart share a home slot, forcing one
  // probe chain through every record.
  constexpr AssetId kBase = 11ULL;
  const AssetId first = kBase;
  const AssetId second = kBase + AssetDatabase::kMaxMeshAssets;
  const AssetId third = kBase + 2ULL * AssetDatabase::kMaxMeshAssets;

  for (const AssetId id : {first, second, third}) {
    if (!engine::renderer::register_mesh_asset(database.get(), id,
                                               "assets/chain.mesh",
                                               MeshHandle{7U})) {
      return 201;
    }
  }

  // A referenced record (register leaves refCount=1, live mesh) must refuse.
  if (engine::renderer::unregister_mesh_asset(database.get(), second)) {
    return 202;
  }

  // Drop the reference and GPU handle, then unregister the chain's middle.
  if (!engine::renderer::release_mesh_asset(database.get(), second)) {
    return 203;
  }
  if (!engine::renderer::set_mesh_asset_state(
          database.get(), second, AssetState::Unloaded,
          engine::renderer::kInvalidMeshHandle)) {
    return 204;
  }
  if (!engine::renderer::unregister_mesh_asset(database.get(), second)) {
    return 205;
  }

  // The record after the tombstone must still resolve through the chain.
  if (engine::renderer::mesh_asset_state(database.get(), third) !=
      AssetState::Ready) {
    return 206;
  }
  if (engine::renderer::mesh_asset_state(database.get(), second) !=
      AssetState::Unloaded) {
    return 207; // unregistered id must read as absent/unloaded
  }

  // The freed slot must be reusable by a new asset.
  const AssetId fresh = kBase + 3ULL * AssetDatabase::kMaxMeshAssets;
  if (!engine::renderer::register_mesh_asset(database.get(), fresh,
                                             "assets/fresh.mesh",
                                             MeshHandle{9U})) {
    return 208;
  }
  if (engine::renderer::mesh_asset_state(database.get(), fresh) !=
      AssetState::Ready) {
    return 209;
  }

  // Double unregister reports failure.
  if (engine::renderer::unregister_mesh_asset(database.get(), second)) {
    return 210;
  }

  return 0;
}

/// A full mesh table keeps its lookups short (#544). The index used to be
/// the record table itself, probed from `id % capacity` and ended only by a
/// never-used slot, so ids sharing a home slot chained through every
/// record and a lookup on the render-prep path walked thousands of slots.
/// Fills the table with exactly those ids, then churns it past the point
/// where the index rebuilds, and bounds every hit and miss.
int verify_full_table_probe_length() {
  using engine::content::AssetId;
  using engine::content::AssetState;
  using engine::renderer::AssetDatabase;

  std::unique_ptr<AssetDatabase> database(new (std::nothrow) AssetDatabase());
  if (database == nullptr) {
    return 900;
  }
  engine::content::clear_asset_catalog(g_catalog);
  engine::renderer::clear_asset_database(database.get());
  engine::content::clear_asset_catalog(g_catalog);

  // Linear probing at most three-quarters full keeps an expected miss
  // under nine slots; 16 leaves room for this id set's clustering and is
  // still two orders of magnitude under the chain these ids built before.
  constexpr std::size_t kMaxProbe = 16U;
  constexpr std::size_t kCapacity = AssetDatabase::kMaxMeshAssets;
  const auto idAt = [](std::size_t i) noexcept {
    return static_cast<AssetId>(11ULL + (i * kCapacity));
  };
  const auto longestProbe = [&database](std::size_t first, std::size_t count,
                                        auto &&idOf) noexcept {
    std::size_t longest = 0U;
    for (std::size_t i = first; i < first + count; ++i) {
      const std::size_t probe = database->meshIndex.probe_length(idOf(i));
      longest = (probe > longest) ? probe : longest;
    }
    return longest;
  };

  for (std::size_t i = 0U; i < kCapacity; ++i) {
    if (!engine::renderer::request_mesh_asset_streaming_load(
            database.get(), idAt(i), "assets/full.mesh")) {
      return 901;
    }
  }
  // An id outside every range below, so the churn's ids stay contiguous.
  if (engine::renderer::request_mesh_asset_streaming_load(
          database.get(), idAt(16U * kCapacity), "assets/full.mesh")) {
    return 902; // one past capacity must be refused
  }
  const std::size_t fullHit = longestProbe(0U, kCapacity, idAt);
  const std::size_t fullMiss = longestProbe(kCapacity, 2U * kCapacity, idAt);
  std::printf("full table: longest hit %zu, longest miss %zu\n", fullHit,
              fullMiss);
  if ((fullHit > kMaxProbe) || (fullMiss > kMaxProbe)) {
    return 903;
  }

  // Churn: each round frees a quarter of the table and fills it with new
  // ids. Sixteen rounds turn the whole table over four times; with no
  // rebuild the tombstones they leave stretch a miss past a thousand slots.
  std::size_t nextId = kCapacity;
  std::size_t oldest = 0U;
  for (std::size_t round = 0U; round < 16U; ++round) {
    for (std::size_t i = 0U; i < kCapacity / 4U; ++i) {
      const AssetId id = idAt(oldest + i);
      if (!engine::renderer::release_mesh_asset(database.get(), id) ||
          !engine::renderer::set_mesh_asset_state(
              database.get(), id, AssetState::Unloaded,
              engine::renderer::kInvalidMeshHandle) ||
          !engine::renderer::unregister_mesh_asset(database.get(), id)) {
        return 904;
      }
    }
    oldest += kCapacity / 4U;
    for (std::size_t i = 0U; i < kCapacity / 4U; ++i) {
      if (!engine::renderer::request_mesh_asset_streaming_load(
              database.get(), idAt(nextId + i), "assets/full.mesh")) {
        return 905;
      }
    }
    nextId += kCapacity / 4U;
  }

  const std::size_t live = nextId - oldest;
  if (live != kCapacity) {
    return 910;
  }
  for (std::size_t i = oldest; i < nextId; ++i) {
    if (engine::renderer::mesh_asset_state(database.get(), idAt(i)) !=
        AssetState::Loading) {
      return 906; // a live record lost through the churn
    }
  }
  if (engine::renderer::mesh_asset_state(database.get(), idAt(0U)) !=
      AssetState::Unloaded) {
    return 907; // a released id must read as absent
  }
  const std::size_t churnHit = longestProbe(oldest, live, idAt);
  const std::size_t churnMiss = longestProbe(0U, oldest, idAt);
  std::printf("after churn: longest hit %zu, longest miss %zu\n", churnHit,
              churnMiss);
  if ((churnHit > kMaxProbe) || (churnMiss > kMaxProbe)) {
    return 908;
  }

  // unregister_mesh_asset used to dereference a null database.
  if (engine::renderer::unregister_mesh_asset(nullptr, idAt(oldest))) {
    return 909;
  }
  return 0;
}

/// Verifies budget eviction clears the coldest unpinned records only, with
/// age hysteresis and retain protection.
int verify_mesh_cache_eviction() {
  using engine::content::AssetId;
  using engine::content::AssetState;
  using engine::renderer::AssetDatabase;
  using engine::renderer::MeshHandle;

  std::unique_ptr<AssetDatabase> database(new (std::nothrow) AssetDatabase());
  if (database == nullptr) {
    return 300;
  }
  engine::content::clear_asset_catalog(g_catalog);
  engine::renderer::clear_asset_database(database.get());
  engine::content::clear_asset_catalog(g_catalog);

  constexpr AssetId kA = 501ULL;
  constexpr AssetId kB = 502ULL;
  constexpr AssetId kC = 503ULL;
  constexpr std::uint64_t kSize = 10ULL;

  const auto makeReady = [&database](AssetId id, const char *path,
                                     std::uint32_t slot) noexcept {
    return engine::renderer::request_mesh_asset_streaming_load(database.get(),
                                                               id, path) &&
           engine::renderer::set_mesh_asset_state(database.get(), id,
                                                  AssetState::Ready,
                                                  MeshHandle{slot}) &&
           engine::renderer::set_mesh_asset_size(database.get(), id, kSize);
  };
  const auto advanceFrames = [&database](std::uint64_t frames) noexcept {
    for (std::uint64_t i = 0ULL; i < frames; ++i) {
      engine::renderer::advance_asset_database_frame(database.get());
    }
  };

  // A at frame 0, B at frame 100, C at frame 200: ages 200/100/0.
  if (!makeReady(kA, "assets/evict_a.mesh", 1U)) {
    return 301;
  }
  advanceFrames(100ULL);
  if (!makeReady(kB, "assets/evict_b.mesh", 2U)) {
    return 302;
  }
  advanceFrames(100ULL);
  if (!makeReady(kC, "assets/evict_c.mesh", 3U)) {
    return 303;
  }

  // 30 resident bytes against a 25-byte budget: exactly the coldest goes.
  if (engine::renderer::evict_mesh_assets_over_budget(database.get(), 25ULL) !=
      1U) {
    return 304;
  }
  if (engine::renderer::mesh_asset_requested_resident(database.get(), kA) ||
      !engine::renderer::mesh_asset_requested_resident(database.get(), kB) ||
      !engine::renderer::mesh_asset_requested_resident(database.get(), kC)) {
    return 305;
  }

  // 20 resident bytes against 15: B is next-coldest; C is younger than the
  // hysteresis window and must survive even though the budget is still over.
  if (engine::renderer::evict_mesh_assets_over_budget(database.get(), 15ULL) !=
      1U) {
    return 306;
  }
  if (engine::renderer::mesh_asset_requested_resident(database.get(), kB) ||
      !engine::renderer::mesh_asset_requested_resident(database.get(), kC)) {
    return 307;
  }
  if (engine::renderer::evict_mesh_assets_over_budget(database.get(), 5ULL) !=
      0U) {
    return 308;
  }

  // Once old enough, C is evictable — unless explicitly retained.
  advanceFrames(100ULL);
  if (!engine::renderer::retain_mesh_asset(database.get(), kC)) {
    return 309;
  }
  if (engine::renderer::evict_mesh_assets_over_budget(database.get(), 5ULL) !=
      0U) {
    return 310;
  }
  if (!engine::renderer::release_mesh_asset(database.get(), kC)) {
    return 311;
  }
  if (engine::renderer::evict_mesh_assets_over_budget(database.get(), 5ULL) !=
      1U) {
    return 312;
  }
  if (engine::renderer::mesh_asset_requested_resident(database.get(), kC)) {
    return 313;
  }

  return 0;
}

/// Verifies register_mesh_asset records are pinned (audit M-28): their
/// size counts against the cache budget, but budget pressure evicts only
/// streamed records and never the pinned builtin, which has no reload
/// path.
int verify_pinned_registration_budget() {
  using engine::content::AssetId;
  using engine::content::AssetState;
  using engine::renderer::AssetDatabase;
  using engine::renderer::MeshHandle;

  std::unique_ptr<AssetDatabase> database(new (std::nothrow) AssetDatabase());
  if (database == nullptr) {
    return 700;
  }
  engine::content::clear_asset_catalog(g_catalog);
  engine::renderer::clear_asset_database(database.get());
  engine::content::clear_asset_catalog(g_catalog);

  constexpr AssetId kBuiltin = 601ULL;
  constexpr AssetId kStreamed = 602ULL;

  if (!engine::renderer::register_mesh_asset(database.get(), kBuiltin,
                                             "builtin://cube",
                                             MeshHandle{1U}) ||
      !engine::renderer::set_mesh_asset_size(database.get(), kBuiltin, 20ULL)) {
    return 701;
  }
  if (!engine::renderer::request_mesh_asset_streaming_load(
          database.get(), kStreamed, "assets/streamed.mesh") ||
      !engine::renderer::set_mesh_asset_state(database.get(), kStreamed,
                                              AssetState::Ready,
                                              MeshHandle{2U}) ||
      !engine::renderer::set_mesh_asset_size(database.get(), kStreamed,
                                             10ULL)) {
    return 702;
  }

  for (std::uint64_t i = 0ULL; i < 100ULL; ++i) {
    engine::renderer::advance_asset_database_frame(database.get());
  }

  if (engine::renderer::evict_mesh_assets_over_budget(database.get(), 25ULL) !=
      1U) {
    return 703;
  }
  if (!engine::renderer::mesh_asset_requested_resident(database.get(),
                                                       kBuiltin) ||
      engine::renderer::mesh_asset_requested_resident(database.get(),
                                                      kStreamed)) {
    return 704;
  }
  if (engine::renderer::evict_mesh_assets_over_budget(database.get(), 0ULL) !=
      0U) {
    return 705;
  }
  if (!engine::renderer::mesh_asset_requested_resident(database.get(),
                                                       kBuiltin)) {
    return 706;
  }

  return 0;
}

/// Verifies an over-long tag is rejected instead of silently truncated
/// into an aliasing tag (audit M-28).
int verify_overlong_tag_rejected() {
  engine::content::AssetMetadata metadata{};
  char longTag[64] = {};
  for (std::size_t i = 0U; i < 40U; ++i) {
    longTag[i] = 'a';
  }
  if (engine::content::asset_metadata_add_tag(&metadata, longTag)) {
    return 800;
  }
  if (metadata.tagCount != 0U) {
    return 801;
  }
  if (!engine::content::asset_metadata_add_tag(&metadata, "short")) {
    return 802;
  }
  return 0;
}

/// Full texture and material tables keep their lookups short (#663), as
/// the mesh table does. Both used to be probed from `id % capacity` and
/// ended only by a never-used slot, so ids sharing a home slot chained
/// through every record, and materials are looked up per draw from the
/// parallel render-prep jobs. Fills both tables with exactly those ids,
/// refuses one past capacity, finds every id, and bounds every hit and
/// miss.
int verify_texture_material_probe_length() {
  using engine::content::AssetId;
  using engine::content::AssetState;
  using engine::renderer::AssetDatabase;

  std::unique_ptr<AssetDatabase> database(new (std::nothrow) AssetDatabase());
  if (database == nullptr) {
    return 1000;
  }
  engine::content::clear_asset_catalog(g_catalog);
  engine::renderer::clear_asset_database(database.get());
  engine::content::clear_asset_catalog(g_catalog);
  // Same bound, and the same reasoning, as the mesh index above.
  constexpr std::size_t kMaxProbe = 16U;

  constexpr std::size_t kTextures = AssetDatabase::kMaxTextureAssets;
  const auto textureId = [](std::size_t i) noexcept {
    return static_cast<AssetId>(7ULL + (i * kTextures));
  };
  for (std::size_t i = 0U; i < kTextures; ++i) {
    if (!engine::renderer::register_texture_asset(
            database.get(), textureId(i), "assets/t.png",
            engine::renderer::TextureHandle{
                static_cast<std::uint32_t>(i + 1U)})) {
      return 1001;
    }
  }
  if (engine::renderer::texture_asset_slot_available(
          database.get(), textureId(4U * kTextures)) ||
      engine::renderer::register_texture_asset(
          database.get(), textureId(4U * kTextures), "assets/t.png",
          engine::renderer::TextureHandle{9999U})) {
    return 1002; // one past capacity must be refused
  }
  std::size_t longest = 0U;
  for (std::size_t i = 0U; i < 2U * kTextures; ++i) {
    if ((i < kTextures) &&
        (engine::renderer::texture_asset_state(database.get(), textureId(i)) !=
         AssetState::Ready)) {
      return 1003; // every registered id resolves to its own record
    }
    const std::size_t probe = database->textureIndex.probe_length(textureId(i));
    longest = (probe > longest) ? probe : longest;
  }
  std::printf("full texture table: longest probe %zu\n", longest);
  if (longest > kMaxProbe) {
    return 1004;
  }

  constexpr std::size_t kMaterials = AssetDatabase::kMaxMaterialAssets;
  const auto materialId = [](std::size_t i) noexcept {
    return static_cast<AssetId>(5ULL + (i * kMaterials));
  };
  engine::renderer::Material params{};
  for (std::size_t i = 0U; i < kMaterials; ++i) {
    params.metallic = static_cast<float>(i) / static_cast<float>(kMaterials);
    if (!engine::renderer::register_material_asset(
            database.get(), materialId(i), "assets/m.mat", params)) {
      return 1005;
    }
  }
  if (engine::renderer::material_asset_slot_available(
          database.get(), materialId(4U * kMaterials)) ||
      engine::renderer::register_material_asset(database.get(),
                                                materialId(4U * kMaterials),
                                                "assets/m.mat", params)) {
    return 1006; // one past capacity must be refused
  }
  longest = 0U;
  for (std::size_t i = 0U; i < 2U * kMaterials; ++i) {
    if (i < kMaterials) {
      const engine::renderer::Material *found =
          engine::renderer::find_material_params(database.get(), materialId(i));
      if ((found == nullptr) ||
          (found->metallic !=
           static_cast<float>(i) / static_cast<float>(kMaterials))) {
        return 1007; // every registered id resolves to its own record
      }
    }
    const std::size_t probe =
        database->materialIndex.probe_length(materialId(i));
    longest = (probe > longest) ? probe : longest;
  }
  std::printf("full material table: longest probe %zu\n", longest);
  if (longest > kMaxProbe) {
    return 1008;
  }

  // Clearing the database empties the indexes with the records.
  engine::renderer::clear_asset_database(database.get());
  engine::content::clear_asset_catalog(g_catalog);
  if ((database->textureIndex.size() != 0U) ||
      (database->materialIndex.size() != 0U) ||
      !engine::renderer::material_asset_slot_available(database.get(),
                                                       materialId(0U))) {
    return 1009;
  }
  return 0;
}

/// The source path of `id`'s entry in `records`, or "" when it has none.
template <typename Records>
const char *source_of(const Records &records, engine::content::AssetId id) {
  for (const auto &record : records) {
    if (record.id == id) {
      return record.sourcePath.data();
    }
  }
  return "";
}

/// relocate_asset_sources points a moved asset's loaded mesh, texture and
/// material entries at its new location under the id they had, leaves
/// other ids alone, and refuses a path that does not fit whole.
int verify_relocated_sources() {
  using engine::renderer::AssetDatabase;
  std::unique_ptr<AssetDatabase> database(new (std::nothrow) AssetDatabase());
  if (database == nullptr) {
    return 1100;
  }
  constexpr engine::content::AssetId kMoved = 41U;
  constexpr engine::content::AssetId kOther = 42U;
  const engine::renderer::Material params{};
  if (!engine::renderer::register_mesh_asset(
          database.get(), kMoved, "C:/p/old/coin.mesh",
          engine::renderer::MeshHandle{1U}) ||
      !engine::renderer::register_texture_asset(
          database.get(), kMoved, "assets/old/coin.png",
          engine::renderer::TextureHandle{1U}) ||
      !engine::renderer::register_material_asset(database.get(), kMoved,
                                                 "assets/old/coin.mat",
                                                 params) ||
      !engine::renderer::register_texture_asset(
          database.get(), kOther, "assets/old/gem.png",
          engine::renderer::TextureHandle{2U})) {
    return 1101;
  }
  const std::string tooLong(300U, 'x');
  if (engine::renderer::relocate_asset_sources(database.get(), kMoved,
                                               tooLong.c_str(), "C:/p/a") ||
      engine::renderer::relocate_asset_sources(database.get(), kMoved,
                                               "assets/a", tooLong.c_str()) ||
      (std::strcmp(source_of(database->textureAssets, kMoved),
                   "assets/old/coin.png") != 0) ||
      (std::strcmp(source_of(database->meshAssets, kMoved),
                   "C:/p/old/coin.mesh") != 0)) {
    return 1102; // a path that does not fit is refused, changing nothing
  }
  if (!engine::renderer::relocate_asset_sources(
          database.get(), kMoved, "assets/new/coin.png",
          "C:/p/new/coin.mesh") ||
      !engine::renderer::relocate_asset_sources(database.get(), 99U,
                                                "assets/x", "C:/p/x")) {
    return 1103; // an id with no entry is not an error
  }
  if ((std::strcmp(source_of(database->meshAssets, kMoved),
                   "C:/p/new/coin.mesh") != 0) ||
      (engine::renderer::mesh_asset_state(database.get(), kMoved) !=
       engine::content::AssetState::Ready)) {
    return 1104; // the mesh entry follows, still loaded
  }
  if ((std::strcmp(source_of(database->textureAssets, kMoved),
                   "assets/new/coin.png") != 0) ||
      (std::strcmp(source_of(database->materialAssets, kMoved),
                   "assets/new/coin.png") != 0) ||
      (std::strcmp(source_of(database->textureAssets, kOther),
                   "assets/old/gem.png") != 0)) {
    return 1105; // the texture and material follow; another id does not
  }
  return 0;
}

} // namespace

/// Runs this executable or test program.
int main() {
  std::unique_ptr<engine::content::AssetCatalog> catalogOwner(
      new (std::nothrow) engine::content::AssetCatalog());
  if (catalogOwner == nullptr) {
    return 1;
  }
  g_catalog = catalogOwner.get();
  const int pinned = verify_pinned_registration_budget();
  if (pinned != 0) {
    std::fprintf(stderr, "pinned registration budget failed: %d\n", pinned);
    return pinned;
  }
  const int tagCheck = verify_overlong_tag_rejected();
  if (tagCheck != 0) {
    std::fprintf(stderr, "overlong tag rejection failed: %d\n", tagCheck);
    return tagCheck;
  }
  const int reclamation = verify_mesh_slot_reclamation();
  if (reclamation != 0) {
    std::fprintf(stderr, "mesh slot reclamation failed: %d\n", reclamation);
    return reclamation;
  }
  const int probeLength = verify_full_table_probe_length();
  if (probeLength != 0) {
    std::fprintf(stderr, "full-table probe length failed: %d\n", probeLength);
    return probeLength;
  }
  const int indexProbe = verify_texture_material_probe_length();
  if (indexProbe != 0) {
    std::fprintf(stderr, "texture/material probe length failed: %d\n",
                 indexProbe);
    return indexProbe;
  }
  const int relocated = verify_relocated_sources();
  if (relocated != 0) {
    std::fprintf(stderr, "relocated sources failed: %d\n", relocated);
    return relocated;
  }
  const int eviction = verify_mesh_cache_eviction();
  if (eviction != 0) {
    std::fprintf(stderr, "mesh cache eviction failed: %d\n", eviction);
    return eviction;
  }
  std::unique_ptr<engine::renderer::AssetDatabase> database(
      new (std::nothrow) engine::renderer::AssetDatabase());
  if (database == nullptr) {
    return 100;
  }
  engine::content::clear_asset_catalog(g_catalog);

  engine::renderer::clear_asset_database(database.get());

  engine::content::clear_asset_catalog(g_catalog);

  constexpr engine::content::AssetId kAssetId = 77ULL;
  constexpr engine::renderer::MeshHandle kMeshHandle{5U};

  if (!engine::renderer::register_mesh_asset(database.get(), kAssetId,
                                             "assets/test.mesh", kMeshHandle)) {
    return 1;
  }

  if (engine::renderer::mesh_asset_state(database.get(), kAssetId) !=
      engine::content::AssetState::Ready) {
    return 2;
  }

  if (!engine::renderer::mesh_asset_requested_resident(database.get(),
                                                       kAssetId)) {
    return 3;
  }

  if (engine::renderer::resolve_mesh_asset(database.get(), kAssetId) !=
      kMeshHandle) {
    return 4;
  }

  if (!engine::renderer::retain_mesh_asset(database.get(), kAssetId)) {
    return 5;
  }

  if (!engine::renderer::release_mesh_asset(database.get(), kAssetId)) {
    return 6;
  }

  if (!engine::renderer::release_mesh_asset(database.get(), kAssetId)) {
    return 7;
  }

  if (engine::renderer::mesh_asset_requested_resident(database.get(),
                                                      kAssetId)) {
    return 8;
  }

  if (engine::renderer::resolve_mesh_asset(database.get(), kAssetId) !=
      kMeshHandle) {
    return 9;
  }

  if (!engine::renderer::set_mesh_asset_state(
          database.get(), kAssetId, engine::content::AssetState::Loading,
          engine::renderer::kInvalidMeshHandle)) {
    return 10;
  }

  if (engine::renderer::mesh_asset_state(database.get(), kAssetId) !=
      engine::content::AssetState::Loading) {
    return 11;
  }

  if (engine::renderer::resolve_mesh_asset(database.get(), kAssetId) !=
      engine::renderer::kInvalidMeshHandle) {
    return 12;
  }

  if (!engine::renderer::set_mesh_asset_state(
          database.get(), kAssetId, engine::content::AssetState::Failed,
          engine::renderer::kInvalidMeshHandle)) {
    return 13;
  }

  if (engine::renderer::resolve_mesh_asset(database.get(), kAssetId) !=
      engine::renderer::kInvalidMeshHandle) {
    return 14;
  }

  if (engine::renderer::set_mesh_asset_state(
          database.get(), kAssetId, engine::content::AssetState::Ready,
          engine::renderer::kInvalidMeshHandle)) {
    return 15;
  }

  if (!engine::renderer::set_mesh_asset_state(
          database.get(), kAssetId, engine::content::AssetState::Ready,
          kMeshHandle)) {
    return 16;
  }

  if (engine::renderer::resolve_mesh_asset(database.get(), kAssetId) !=
      kMeshHandle) {
    return 17;
  }

  constexpr engine::content::AssetId kStreamingAssetId = 78ULL;
  if (!engine::renderer::request_mesh_asset_streaming_load(
          database.get(), kStreamingAssetId, "assets/streamed.mesh")) {
    return 28;
  }
  if (!engine::renderer::mesh_asset_requested_resident(database.get(),
                                                       kStreamingAssetId)) {
    return 29;
  }
  if (engine::renderer::mesh_asset_state(database.get(), kStreamingAssetId) !=
      engine::content::AssetState::Loading) {
    return 30;
  }
  if (engine::renderer::resolve_mesh_asset(database.get(),
                                           kStreamingAssetId) !=
      engine::renderer::kInvalidMeshHandle) {
    return 31;
  }

  const char *tempA = "asset_db_hash_a.tmp";
  const char *tempB = "asset_db_hash_b.tmp";
  if (!write_temp_file(tempA, "mesh-v1") ||
      !write_temp_file(tempB, "mesh-v1")) {
    std::remove(tempA);
    std::remove(tempB);
    return 18;
  }

  const engine::content::AssetId idA1 =
      engine::content::make_asset_id_from_file(tempA);
  const engine::content::AssetId idB1 =
      engine::content::make_asset_id_from_file(tempB);
  if ((idA1 == engine::content::kInvalidAssetId) || (idA1 != idB1)) {
    std::remove(tempA);
    std::remove(tempB);
    return 19;
  }

  if (!write_temp_file(tempB, "mesh-v2")) {
    std::remove(tempA);
    std::remove(tempB);
    return 20;
  }

  const engine::content::AssetId idB2 =
      engine::content::make_asset_id_from_file(tempB);
  if ((idB2 == engine::content::kInvalidAssetId) || (idB2 == idB1)) {
    std::remove(tempA);
    std::remove(tempB);
    return 21;
  }

  const engine::content::AssetId missingFileId =
      engine::content::make_asset_id_from_file("definitely_missing.mesh");
  const engine::content::AssetId missingPathId =
      engine::content::make_asset_id_from_path("definitely_missing.mesh");
  std::remove(tempA);
  std::remove(tempB);
  if ((missingFileId == engine::content::kInvalidAssetId) ||
      (missingFileId != missingPathId)) {
    return 22;
  }

  engine::content::AssetMetadata validMetadata{};
  validMetadata.assetId = 88ULL;
  validMetadata.tagCount = engine::content::AssetMetadata::kMaxTags;
  validMetadata.dependencyCount =
      engine::content::AssetMetadata::kMaxDependencies;
  if (!engine::content::register_asset_metadata(g_catalog, validMetadata)) {
    return 23;
  }

  engine::content::AssetMetadata invalidTags{};
  invalidTags.assetId = 89ULL;
  invalidTags.tagCount = engine::content::AssetMetadata::kMaxTags + 1U;
  if (engine::content::register_asset_metadata(g_catalog, invalidTags)) {
    return 24;
  }
  if (engine::content::find_asset_metadata(g_catalog, invalidTags.assetId) !=
      nullptr) {
    return 25;
  }

  engine::content::AssetMetadata invalidDeps{};
  invalidDeps.assetId = 90ULL;
  invalidDeps.dependencyCount =
      engine::content::AssetMetadata::kMaxDependencies + 1U;
  if (engine::content::register_asset_metadata(g_catalog, invalidDeps)) {
    return 26;
  }
  if (engine::content::find_asset_metadata(g_catalog, invalidDeps.assetId) !=
      nullptr) {
    return 27;
  }

  return 0;
}
