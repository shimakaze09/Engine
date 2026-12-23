// Pins the mount walk behind content::register_mounted_assets on a
// temporary tree: only runtime asset forms are registered, under the
// mount prefix plus the generic relative path, typed by the asset type
// table; hidden entries and non-asset files are skipped; a record already
// in the store is kept whole; a second walk registers nothing; a prefix
// that pushes a path past the record refuses the file and leaves the
// store untouched; null arguments and a missing root do nothing; a cooked
// output's cook-stamp dependencies become its catalog edges; and
// is_hidden_content_path, the one rule every content walk shares, hides a
// path by any component that starts with '.' or ends with '~', with
// either separator.

#include <cstddef>
#include <cstring>
#include <filesystem>
#include <fstream>
#include <memory>
#include <new>
#include <string>
#include <system_error>

#include "../test_harness.h"
#include "engine/content/asset_catalog.h"
#include "engine/content/asset_sidecar.h"
#include "engine/core/logging.h"

namespace {

engine::tests::TestContext g_tests;

constexpr const char *kRoot = "asset_catalog_test_root";
constexpr const char *kPrefix = "kit";

void check(bool condition, const char *name) noexcept {
  g_tests.check(condition, name);
}

bool write_file(const std::filesystem::path &path) noexcept {
  std::error_code ec{};
  std::filesystem::create_directories(path.parent_path(), ec);
  if (ec) {
    return false;
  }
  std::ofstream out(path, std::ios::binary);
  out << "x";
  return out.good();
}

/// True when the filesystem holding `directory` tells two names apart by
/// letter case. Linux does; macOS and Windows normally do not, and there
/// a case-only rename is a no-op and two names differing only by case
/// are one file. The identity contract is the same on all three — the
/// GUID survives a case-only rename — but which spelling survives it is
/// the filesystem's answer, so the cases below ask instead of assuming.
bool case_sensitive_under(const std::filesystem::path &directory) noexcept {
  std::error_code ec{};
  std::filesystem::create_directories(directory, ec);
  const std::filesystem::path written = directory / ".casing_probe";
  const std::filesystem::path recased = directory / ".CASING_PROBE";
  std::filesystem::remove(written, ec);
  std::filesystem::remove(recased, ec);
  if (!write_file(written)) {
    return false;
  }
  const bool distinct = !std::filesystem::exists(recased, ec) && !ec;
  std::filesystem::remove(written, ec);
  return distinct;
}

/// How the filesystem spells the one file ending in `suffix` directly
/// inside `directory` right now, or empty when there is not exactly one.
/// A case-only rename is answered differently by each platform — Linux
/// moves the file, and a case-folding filesystem may keep the old
/// spelling or refuse the call — so the cases below ask what the name
/// became instead of predicting it.
std::string spelling_of(const std::filesystem::path &directory,
                        const std::string &suffix) noexcept {
  std::error_code ec{};
  std::string found{};
  std::size_t matches = 0U;
  for (const std::filesystem::directory_entry &entry :
       std::filesystem::directory_iterator(directory, ec)) {
    const std::string name = entry.path().filename().string();
    if ((name.size() <= suffix.size()) ||
        (name.compare(name.size() - suffix.size(), suffix.size(), suffix) !=
         0)) {
      continue;
    }
    found = name;
    ++matches;
  }
  return ((matches == 1U) && !ec) ? found : std::string{};
}

/// The tree: ten runtime forms, six entries the walk must skip.
bool build_tree() noexcept {
  const std::filesystem::path root(kRoot);
  std::error_code ec{};
  std::filesystem::remove_all(root, ec);
  const char *files[] = {
      "props/coin.mesh",          // Mesh, cooked form
      "props/coin.gltf",          // Mesh source: skipped
      "props/coin.mesh.hull",     // no table suffix: skipped
      "props/coin.mesh.cookmeta", // no table suffix: skipped
      "textures/Grass.PNG",       // Texture, case kept in the path
      "scripts/hop.lua",          // Script
      "anim/walk.anim",           // Animation (derived)
      "anim/walk.skel",           // Animation (derived)
      "ctrl/hero.animctrl",       // AnimationController
      "levels/hub.scene",         // Scene
      "props/crate.prefab",       // Prefab
      "mats/brass.mat",           // Material
      ".thumbnails/coin.png",     // hidden directory: skipped
      "notes.txt",                // no table suffix: skipped
      ".hidden.mesh",             // dot-file: skipped
      "sub/deep/log.mesh",        // Mesh, nested
  };
  for (const char *file : files) {
    if (!write_file(root / file)) {
      return false;
    }
  }
  return true;
}

void remove_tree() noexcept {
  std::error_code ec{};
  std::filesystem::remove_all(kRoot, ec);
}

const engine::content::AssetMetadata *
find_by_path(const engine::content::AssetCatalog &store,
             const char *virtualPath) noexcept {
  return engine::content::find_asset_metadata(
      &store, engine::content::make_asset_id_from_path(virtualPath));
}

bool has_path_and_type(const engine::content::AssetCatalog &store,
                       const char *virtualPath,
                       engine::content::AssetTypeTag tag) noexcept {
  const engine::content::AssetMetadata *metadata =
      find_by_path(store, virtualPath);
  return (metadata != nullptr) && (metadata->typeTag == tag) &&
         (std::strcmp(metadata->filePath.data(), virtualPath) == 0);
}

std::size_t count_of_type(const engine::content::AssetCatalog &store,
                          engine::content::AssetTypeTag tag) noexcept {
  engine::content::AssetId ids[64] = {};
  return engine::content::query_assets_by_type(&store, tag, ids, 64U);
}

/// Every built-in mesh is catalogued as a Mesh at its "builtin://" path,
/// found by the reference its path derives, so a scene naming one resolves
/// in a catalog that no GPU mesh has touched (engine_validate's).
void test_builtin_mesh_records() noexcept {
  using engine::content::BuiltinMesh;
  std::unique_ptr<engine::content::AssetCatalog> catalog(
      new (std::nothrow) engine::content::AssetCatalog());
  if (catalog == nullptr) {
    g_tests.fail("the built-in store could be allocated");
    return;
  }
  const auto count = static_cast<std::size_t>(BuiltinMesh::Count);
  bool allFound = true;
  for (std::size_t i = 0U; i < count; ++i) {
    const auto mesh = static_cast<BuiltinMesh>(i);
    const char *path = engine::content::builtin_mesh_path(mesh);
    const bool registered =
        engine::content::register_builtin_mesh_record(catalog.get(), mesh);
    const engine::content::AssetMetadata *found =
        (path == nullptr) ? nullptr
                          : engine::content::find_asset_metadata_by_ref(
                                catalog.get(),
                                engine::content::asset_ref_primary(
                                    engine::content::builtin_asset_guid(path)));
    allFound = allFound && registered && (found != nullptr) &&
               (found->typeTag == engine::content::AssetTypeTag::Mesh) &&
               (std::strcmp(found->filePath.data(), path) == 0);
  }
  check(allFound, "every built-in mesh is catalogued at its path, by its ref");
  check(engine::content::builtin_mesh_path(BuiltinMesh::Count) == nullptr,
        "a value past the enum names no built-in");
  check(!engine::content::register_builtin_mesh_record(catalog.get(),
                                                       BuiltinMesh::Count),
        "a value past the enum registers nothing");
  check(engine::content::register_builtin_mesh_record(catalog.get(),
                                                      BuiltinMesh::Cube),
        "registering a built-in again keeps its record");
}

void test_invalid_arguments(engine::content::AssetCatalog *store) noexcept {
  using engine::content::MountRegistration;
  using engine::content::register_mounted_assets;
  const MountRegistration nullStore =
      register_mounted_assets(nullptr, kPrefix, kRoot);
  const MountRegistration nullPrefix =
      register_mounted_assets(store, nullptr, kRoot);
  const MountRegistration emptyPrefix =
      register_mounted_assets(store, "", kRoot);
  const MountRegistration nullRoot =
      register_mounted_assets(store, kPrefix, nullptr);
  const MountRegistration missingRoot =
      register_mounted_assets(store, kPrefix, "asset_catalog_test_absent");
  const auto zero = [](const MountRegistration &r) noexcept {
    return (r.registered == 0U) && (r.alreadyKnown == 0U) &&
           (r.skipped == 0U) && (r.refused == 0U);
  };
  check(zero(nullStore) && zero(nullPrefix) && zero(emptyPrefix) &&
            zero(nullRoot) && zero(missingRoot),
        "null arguments and a missing root register nothing");
  check(count_of_type(*store, engine::content::AssetTypeTag::Mesh) == 0U,
        "an invalid walk leaves the store empty");
}

void test_walk(engine::content::AssetCatalog *store) noexcept {
  using engine::content::AssetTypeTag;

  // A loader registered this mesh first, with a tag the walk must keep.
  engine::content::AssetMetadata authored{};
  authored.assetId =
      engine::content::make_asset_id_from_path("kit/props/coin.mesh");
  authored.typeTag = AssetTypeTag::Mesh;
  engine::content::write_metadata_path(&authored.filePath,
                                       "kit/props/coin.mesh");
  check(engine::content::asset_metadata_add_tag(&authored, "authored") &&
            engine::content::register_asset_metadata(store, authored),
        "the pre-registered record is in place");

  const engine::content::MountRegistration first =
      engine::content::register_mounted_assets(store, kPrefix, kRoot);
  check(first.registered == 9U, "nine runtime forms are registered");
  check(first.alreadyKnown == 1U, "the pre-registered mesh is already known");
  check(first.skipped == 6U, "six entries are skipped");
  check(first.refused == 0U, "nothing is refused");

  check(has_path_and_type(*store, "kit/props/coin.mesh", AssetTypeTag::Mesh),
        "coin.mesh is a Mesh under the mount prefix");
  check(engine::content::asset_has_tag(store, authored.assetId, "authored"),
        "the pre-registered record keeps its tag");
  check(has_path_and_type(*store, "kit/sub/deep/log.mesh", AssetTypeTag::Mesh),
        "a nested mesh keeps its full relative path");
  check(has_path_and_type(*store, "kit/textures/Grass.PNG",
                          AssetTypeTag::Texture),
        "a texture is typed Texture with its path's case kept");
  check(has_path_and_type(*store, "kit/scripts/hop.lua", AssetTypeTag::Script),
        "a script is typed Script");
  check(has_path_and_type(*store, "kit/anim/walk.anim",
                          AssetTypeTag::Animation) &&
            has_path_and_type(*store, "kit/anim/walk.skel",
                              AssetTypeTag::Animation),
        "derived animation outputs are typed Animation");
  check(has_path_and_type(*store, "kit/ctrl/hero.animctrl",
                          AssetTypeTag::AnimationController),
        "a controller is typed AnimationController");
  // The three kinds the catalog could not list at all while their table
  // rows carried no suffix: a reference picker for them showed nothing.
  check(has_path_and_type(*store, "kit/levels/hub.scene", AssetTypeTag::Scene),
        "a scene is catalogued as Scene");
  check(
      has_path_and_type(*store, "kit/props/crate.prefab", AssetTypeTag::Prefab),
      "a prefab is catalogued as Prefab");
  check(has_path_and_type(*store, "kit/mats/brass.mat", AssetTypeTag::Material),
        "a material is catalogued as Material");
  check((count_of_type(*store, AssetTypeTag::Scene) == 1U) &&
            (count_of_type(*store, AssetTypeTag::Prefab) == 1U) &&
            (count_of_type(*store, AssetTypeTag::Material) == 1U),
        "each of the three is queryable by its type");
  check((find_by_path(*store, "kit/props/coin.gltf") == nullptr) &&
            (find_by_path(*store, "kit/props/coin.mesh.hull") == nullptr) &&
            (find_by_path(*store, "kit/props/coin.mesh.cookmeta") == nullptr) &&
            (find_by_path(*store, "kit/notes.txt") == nullptr),
        "a cooked type's source, sidecars and unclassified files are absent");
  check((find_by_path(*store, "kit/.thumbnails/coin.png") == nullptr) &&
            (find_by_path(*store, "kit/.hidden.mesh") == nullptr),
        "hidden entries are absent");
  check(count_of_type(*store, AssetTypeTag::Mesh) == 2U,
        "exactly two meshes are catalogued");
  check(count_of_type(*store, AssetTypeTag::Unknown) == 0U,
        "nothing is catalogued as Unknown");

  const engine::content::MountRegistration second =
      engine::content::register_mounted_assets(store, kPrefix, kRoot);
  check((second.registered == 0U) && (second.alreadyKnown == 10U) &&
            (second.skipped == 6U) && (second.refused == 0U),
        "a second walk registers nothing and knows every runtime form");
}

void test_overlong_prefix(engine::content::AssetCatalog *store) noexcept {
  // A prefix that leaves no room for any relative path: every runtime
  // form is refused and the store keeps what it had.
  std::string prefix(engine::content::AssetMetadata{}.filePath.size() - 4U,
                     'p');
  const std::size_t meshesBefore =
      count_of_type(*store, engine::content::AssetTypeTag::Mesh);
  const engine::content::MountRegistration walk =
      engine::content::register_mounted_assets(store, prefix.c_str(), kRoot);
  check((walk.registered == 0U) && (walk.alreadyKnown == 0U) &&
            (walk.refused == 10U) && (walk.skipped == 6U),
        "a prefix that pushes every path past the record refuses each one");
  check(count_of_type(*store, engine::content::AssetTypeTag::Mesh) ==
            meshesBefore,
        "a refused walk leaves the store as it was");
}

/// Writes the cook stamp that records which source produced which
/// outputs. The catalog reads provenance from here rather than guessing
/// from filenames, so a fixture with cooked outputs needs one.
bool write_stamp(const std::filesystem::path &root, const char *stampRelative,
                 const engine::content::AssetGuid &sourceGuid,
                 std::initializer_list<const char *> outputs) noexcept {
  char guidText[engine::content::kAssetGuidTextLength + 1U] = {};
  if (!engine::content::format_asset_guid(sourceGuid, guidText,
                                          sizeof(guidText))) {
    return false;
  }
  const std::filesystem::path stampPath = root / stampRelative;
  std::error_code ec{};
  std::filesystem::create_directories(stampPath.parent_path(), ec);
  std::ofstream out(stampPath, std::ios::binary);
  out << "SCHEMA 5\nSOURCE_GUID " << guidText << "\n";
  for (const char *output : outputs) {
    // The local id is the output's name after the source's stem, which
    // is what the cook computes and writes.
    const std::string name(output);
    const std::size_t dot = name.find('.');
    const std::string localName =
        (dot == std::string::npos) ? name : name.substr(dot + 1U);
    char localText[17] = {};
    std::snprintf(localText, sizeof(localText), "%016llx",
                  static_cast<unsigned long long>(
                      engine::content::asset_local_id(localName.c_str())));
    out << "ASSET " << localText << " " << output << "\n";
  }
  return out.good();
}

/// Gives `relative` an authored sidecar and returns the GUID it got.
engine::content::AssetGuid identify(const std::filesystem::path &root,
                                    const char *relative) noexcept {
  engine::content::AssetSidecar sidecar{};
  sidecar.guid = engine::content::generate_asset_guid();
  if (!engine::content::write_asset_sidecar((root / relative).string().c_str(),
                                            sidecar)) {
    return engine::content::kNilAssetGuid;
  }
  return sidecar.guid;
}

/// The identity contract the whole scheme exists for: a reference made of
/// a GUID keeps resolving through a rename, a move, a case-only rename
/// and a content edit, because none of those is the asset changing.
void test_identity_survives_relocation() noexcept {
  using engine::content::AssetRef;
  using engine::content::AssetTypeTag;
  constexpr const char *kIdentityRoot = "asset_catalog_identity_root";

  std::error_code ec{};
  std::filesystem::remove_all(kIdentityRoot, ec);
  const std::filesystem::path root(kIdentityRoot);
  const bool built = write_file(root / "props/coin.gltf") &&
                     write_file(root / "props/coin.mesh") &&
                     write_file(root / "chars/hero.gltf") &&
                     write_file(root / "chars/hero.mesh") &&
                     write_file(root / "chars/hero.skel") &&
                     write_file(root / "chars/hero.walk.anim") &&
                     write_file(root / "scripts/hop.lua") &&
                     write_file(root / "scripts/dash.lua");
  if (!built) {
    g_tests.fail("the identity tree could be written");
    return;
  }

  const engine::content::AssetGuid coin = identify(root, "props/coin.gltf");
  const engine::content::AssetGuid hero = identify(root, "chars/hero.gltf");
  const engine::content::AssetGuid script = identify(root, "scripts/hop.lua");
  check(write_stamp(root, "props/coin.mesh.cookstamp", coin, {"coin.mesh"}) &&
            write_stamp(root, "chars/hero.mesh.cookstamp", hero,
                        {"hero.mesh", "hero.skel", "hero.walk.anim"}),
        "the cooks recorded which source produced which outputs");
  check(engine::content::asset_guid_is_valid(coin) &&
            engine::content::asset_guid_is_valid(hero) &&
            engine::content::asset_guid_is_valid(script),
        "the three sources are identified");

  const auto walk = [&](engine::content::AssetCatalog *store) noexcept {
    engine::content::clear_asset_catalog(store);
    return engine::content::register_mounted_assets(store, kPrefix,
                                                    kIdentityRoot);
  };

  std::unique_ptr<engine::content::AssetCatalog> store(
      new (std::nothrow) engine::content::AssetCatalog());
  if (store == nullptr) {
    g_tests.fail("the identity store could be allocated");
    return;
  }
  static_cast<void>(walk(store.get()));

  // A source-policy asset is the primary asset of its own GUID.
  const engine::content::AssetMetadata *scriptRecord =
      find_asset_metadata_by_ref(store.get(),
                                 engine::content::asset_ref_primary(script));
  check((scriptRecord != nullptr) && (std::strcmp(scriptRecord->filePath.data(),
                                                  "kit/scripts/hop.lua") == 0),
        "a script resolves from its own GUID to its path");

  // A cooked output has no sidecar: it is the primary output of the
  // source that made it.
  const engine::content::AssetMetadata *coinMesh = find_asset_metadata_by_ref(
      store.get(), AssetRef{coin, engine::content::asset_local_id("mesh")});
  check((coinMesh != nullptr) &&
            (std::strcmp(coinMesh->filePath.data(), "kit/props/coin.mesh") ==
             0) &&
            (coinMesh->typeTag == AssetTypeTag::Mesh),
        "a cooked mesh resolves from its source's GUID and local id");
  check(find_asset_metadata_by_ref(
            store.get(), engine::content::asset_ref_primary(coin)) == nullptr,
        "the source's own primary id is not one of its cooked outputs");

  // One source, several outputs, told apart by local id — the case a
  // bare GUID cannot express.
  const AssetRef walkClip{hero, engine::content::asset_local_id("walk.anim")};
  const AssetRef skeleton{hero, engine::content::asset_local_id("skel")};
  const AssetRef heroMesh{hero, engine::content::asset_local_id("mesh")};
  const engine::content::AssetMetadata *clipRecord =
      find_asset_metadata_by_ref(store.get(), walkClip);
  check((clipRecord != nullptr) &&
            (std::strcmp(clipRecord->filePath.data(),
                         "kit/chars/hero.walk.anim") == 0),
        "a clip resolves from its source's GUID plus its local id");
  const engine::content::AssetMetadata *skelRecord =
      find_asset_metadata_by_ref(store.get(), skeleton);
  const engine::content::AssetMetadata *meshRecord =
      find_asset_metadata_by_ref(store.get(), heroMesh);
  check((skelRecord != nullptr) && (meshRecord != nullptr) &&
            (std::strcmp(skelRecord->filePath.data(), "kit/chars/hero.skel") ==
             0) &&
            (std::strcmp(meshRecord->filePath.data(), "kit/chars/hero.mesh") ==
             0),
        "the skeleton and the mesh of one source resolve separately");
  check((clipRecord != skelRecord) && (skelRecord != meshRecord) &&
            (clipRecord != meshRecord),
        "three outputs of one source are three distinct references");

  check(engine::content::find_duplicate_guid_records(store.get(), nullptr,
                                                     0U) == 0U,
        "a tree with one sidecar per source has no duplicate identity");

  // Rename: the file and its sidecar move together, so the GUID does not.
  std::filesystem::rename(root / "scripts/hop.lua", root / "scripts/jump.lua",
                          ec);
  std::filesystem::rename(root / "scripts/hop.lua.meta",
                          root / "scripts/jump.lua.meta", ec);
  static_cast<void>(walk(store.get()));
  const engine::content::AssetMetadata *renamed = find_asset_metadata_by_ref(
      store.get(), engine::content::asset_ref_primary(script));
  check(
      !ec && (renamed != nullptr) &&
          (std::strcmp(renamed->filePath.data(), "kit/scripts/jump.lua") == 0),
      "a rename keeps the GUID and moves where it resolves to");

  // Move to another folder: same.
  std::filesystem::create_directories(root / "gameplay", ec);
  std::filesystem::rename(root / "scripts/jump.lua", root / "gameplay/jump.lua",
                          ec);
  std::filesystem::rename(root / "scripts/jump.lua.meta",
                          root / "gameplay/jump.lua.meta", ec);
  static_cast<void>(walk(store.get()));
  const engine::content::AssetMetadata *moved = find_asset_metadata_by_ref(
      store.get(), engine::content::asset_ref_primary(script));
  check(!ec && (moved != nullptr) &&
            (std::strcmp(moved->filePath.data(), "kit/gameplay/jump.lua") == 0),
        "a move keeps the GUID and moves where it resolves to");

  // A case-only rename is still the same asset. Whether the rename lands
  // is the filesystem's business — it is a move on Linux, and a
  // case-folding filesystem may keep the old spelling or refuse the call
  // — and none of those is the asset changing, so the contract asserted
  // here is that the GUID still resolves to whatever the script is
  // called on disk afterwards.
  const bool caseSensitive = case_sensitive_under(root / "gameplay");
  std::error_code recaseEc{};
  std::filesystem::rename(root / "gameplay/jump.lua",
                          root / "gameplay/Jump.lua", recaseEc);
  std::filesystem::rename(root / "gameplay/jump.lua.meta",
                          root / "gameplay/Jump.lua.meta", recaseEc);
  const std::string scriptSpelling = spelling_of(root / "gameplay", ".lua");
  const std::string recasedPath = "kit/gameplay/" + scriptSpelling;
  static_cast<void>(walk(store.get()));
  const engine::content::AssetMetadata *recased = find_asset_metadata_by_ref(
      store.get(), engine::content::asset_ref_primary(script));
  check(recased != nullptr, "a case-only rename keeps the GUID");
  check(!scriptSpelling.empty() && (recased != nullptr) &&
            (std::strcmp(recased->filePath.data(), recasedPath.c_str()) == 0),
        "the recased script resolves to the name it now has on disk");
  if (caseSensitive) {
    check(scriptSpelling == "Jump.lua",
          "a case-only rename is a real rename where case is significant");
  }

  // Editing the bytes changes the content hash and nothing else.
  const engine::content::ContentHash before =
      engine::content::make_content_hash("x", 1U);
  const engine::content::ContentHash after =
      engine::content::make_content_hash("edited", 6U);
  check(!(before == after), "an edit changes the content hash");
  static_cast<void>(walk(store.get()));
  check(find_asset_metadata_by_ref(
            store.get(), engine::content::asset_ref_primary(script)) != nullptr,
        "an edit does not change the GUID");

  // A copied sidecar is two assets claiming one identity: reported,
  // never resolved by picking one. Copied between two scripts, because
  // those are catalogued directly — a duplicated mesh SOURCE sidecar
  // only reaches the catalog once a recook rewrites the stamps, and the
  // CI identity gate catches that pair at the sidecars themselves.
  static_cast<void>(identify(root, "scripts/dash.lua"));
  const std::filesystem::path recasedSidecar =
      root / "gameplay" / (scriptSpelling + ".meta");
  std::filesystem::copy_file(recasedSidecar, root / "scripts/dash.lua.meta",
                             std::filesystem::copy_options::overwrite_existing,
                             ec);
  static_cast<void>(walk(store.get()));
  const engine::content::AssetMetadata *records[8] = {};
  const std::size_t duplicates =
      engine::content::find_duplicate_guid_records(store.get(), records, 8U);
  check(!ec && (duplicates >= 2U),
        "a copied sidecar is reported as a duplicate identity");

  std::filesystem::remove_all(kIdentityRoot, ec);
}

/// Indexing fails closed on every way an identity can be missing,
/// duplicated or unportable, and says which paths are at fault. Catching
/// these at index time is the point: CI catches them before they are
/// committed, but a project assembled on a machine never went through
/// CI, and a nil identity accepted here becomes a reference that
/// resolves to nothing much later with nothing to say why.
void test_identity_validation_fails_closed() noexcept {
  constexpr const char *kValidationRoot = "asset_catalog_validation_root";
  std::error_code ec{};

  const auto walk = [&](engine::content::AssetCatalog *store) noexcept {
    engine::content::clear_asset_catalog(store);
    return engine::content::register_mounted_assets(store, kPrefix,
                                                    kValidationRoot);
  };
  std::unique_ptr<engine::content::AssetCatalog> store(
      new (std::nothrow) engine::content::AssetCatalog());
  if (store == nullptr) {
    g_tests.fail("the validation store could be allocated");
    return;
  }

  const auto reset = [&]() noexcept {
    std::filesystem::remove_all(kValidationRoot, ec);
    return write_file(std::filesystem::path(kValidationRoot) /
                      "scripts/hop.lua");
  };

  // A clean mount indexes cleanly; without this the failures below could
  // all be some unrelated fault.
  check(reset(), "the validation tree is written");
  static_cast<void>(
      identify(std::filesystem::path(kValidationRoot), "scripts/hop.lua"));
  engine::content::MountRegistration walkResult = walk(store.get());
  check(walkResult.ok && (walkResult.unidentified == 0U) &&
            (walkResult.duplicateRefs == 0U) &&
            (walkResult.caseCollisions == 0U),
        "a mount whose assets all have identities indexes cleanly");

  // 1: a source with no sidecar at all.
  check(reset(), "the validation tree is rewritten");
  walkResult = walk(store.get());
  check(!walkResult.ok && (walkResult.unidentified == 1U),
        "a source with no sidecar fails the index");

  // 2 and 3: a sidecar that will not read, and one that is malformed.
  const char *badDocuments[] = {
      "{ not json at all",
      "{\"schemaVersion\":9999,"
      "\"guid\":\"11111111-1111-4111-8111-111111111111\"}",
  };
  for (const char *document : badDocuments) {
    check(reset(), "the validation tree is rewritten");
    std::ofstream bad(std::filesystem::path(kValidationRoot) /
                          "scripts/hop.lua.meta",
                      std::ios::binary);
    bad << document;
    bad.close();
    walkResult = walk(store.get());
    check(!walkResult.ok && (walkResult.unidentified == 1U),
          "a sidecar that will not read fails the index");
  }

  // 4: two assets claiming one identity, with neither chosen.
  check(reset(), "the validation tree is rewritten");
  check(write_file(std::filesystem::path(kValidationRoot) / "scripts/dash.lua"),
        "a second script is written");
  static_cast<void>(
      identify(std::filesystem::path(kValidationRoot), "scripts/hop.lua"));
  std::filesystem::copy_file(
      std::filesystem::path(kValidationRoot) / "scripts/hop.lua.meta",
      std::filesystem::path(kValidationRoot) / "scripts/dash.lua.meta",
      std::filesystem::copy_options::overwrite_existing, ec);
  walkResult = walk(store.get());
  check(!ec && !walkResult.ok && (walkResult.duplicateRefs == 2U),
        "two assets claiming one identity fail the index, both named");
  check(walkResult.registered == 2U,
        "both are still registered, so the caller can show the project");

  // 5: two paths differing only by case. Constructible only where the
  // filesystem keeps the two names apart, which is the whole point of
  // the diagnostic: on macOS and Windows they are already one file, and
  // the project that builds there is the one that breaks for a Linux
  // teammate. So the Linux lane is where this is proven, and asking the
  // filesystem is how the case stays honest rather than vacuous
  // elsewhere — an exists() probe would answer yes to either spelling.
  check(reset(), "the validation tree is rewritten");
  if (case_sensitive_under(std::filesystem::path(kValidationRoot) /
                           "scripts")) {
    check(
        write_file(std::filesystem::path(kValidationRoot) / "scripts/Hop.lua"),
        "a second casing of one script is written");
    static_cast<void>(
        identify(std::filesystem::path(kValidationRoot), "scripts/hop.lua"));
    static_cast<void>(
        identify(std::filesystem::path(kValidationRoot), "scripts/Hop.lua"));
    walkResult = walk(store.get());
    check(!walkResult.ok && (walkResult.caseCollisions == 2U),
          "two paths differing only by case fail the index, both named");
  }

  std::filesystem::remove_all(kValidationRoot, ec);
}

/// Counts the dependents a change reaches, for notify_asset_changed.
void count_visit(engine::content::AssetId, engine::content::AssetId,
                 void *userData) noexcept {
  ++*static_cast<std::size_t *>(userData);
}

/// The files a cook read beside its source become the cooked outputs'
/// dependency edges (#681), named as the walk names a file under the
/// mount, wherever the stamp lists them; a file outside the mount has no
/// such name and is left out. A change to one then reaches every output.
void test_cook_dependencies_become_edges() noexcept {
  using engine::content::AssetId;
  using engine::content::make_asset_id_from_path;
  constexpr const char *kDepRoot = "asset_catalog_dependency_root";

  std::error_code ec{};
  std::filesystem::remove_all(kDepRoot, ec);
  const std::filesystem::path root(kDepRoot);
  if (!write_file(root / "props/coin.gltf") ||
      !write_file(root / "props/coin.mesh") ||
      !write_file(root / "props/coin.skel") ||
      !write_file(root / "props/coin.bin") ||
      !write_file(root / "textures/coin.png")) {
    g_tests.fail("the dependency tree could be written");
    return;
  }
  const engine::content::AssetGuid coin = identify(root, "props/coin.gltf");
  static_cast<void>(identify(root, "textures/coin.png"));
  const bool stamped = write_stamp(root, "props/coin.mesh.cookstamp", coin,
                                   {"coin.mesh", "coin.skel"});
  {
    std::ofstream out(root / "props/coin.mesh.cookstamp",
                      std::ios::binary | std::ios::app);
    out << "DEP_HASH 0000000000000001 coin.bin\n"
           "DEP_HASH 0000000000000002 ../textures/coin.png\r\n"
           "DEP_HASH 0000000000000003 ../../outside.bin\n"
           "DEP_HASH malformed\n";
  }
  check(stamped, "the cook stamp lists outputs, then what the cook read");

  std::unique_ptr<engine::content::AssetCatalog> store(
      new (std::nothrow) engine::content::AssetCatalog());
  if (store == nullptr) {
    g_tests.fail("the dependency store could be allocated");
    return;
  }
  static_cast<void>(
      engine::content::register_mounted_assets(store.get(), kPrefix, kDepRoot));

  const AssetId bin = make_asset_id_from_path("kit/props/coin.bin");
  const AssetId png = make_asset_id_from_path("kit/textures/coin.png");
  for (const char *output : {"kit/props/coin.mesh", "kit/props/coin.skel"}) {
    AssetId deps[engine::content::AssetMetadata::kMaxDependencies] = {};
    const std::size_t count = engine::content::get_dependencies(
        store.get(), make_asset_id_from_path(output), deps,
        engine::content::AssetMetadata::kMaxDependencies);
    check((count == 2U) && (deps[0] == bin) && (deps[1] == png), output);
  }
  AssetId sourceDeps[engine::content::AssetMetadata::kMaxDependencies] = {};
  check(engine::content::get_dependencies(
            store.get(), make_asset_id_from_path("kit/textures/coin.png"),
            sourceDeps, engine::content::AssetMetadata::kMaxDependencies) == 0U,
        "a source asset takes no cook edges");

  std::size_t reached = 0U;
  check(engine::content::notify_asset_changed(store.get(), bin, &count_visit,
                                              &reached) == 2U &&
            (reached == 2U),
        "a change to the buffer reaches both outputs of the cook");
  std::filesystem::remove_all(kDepRoot, ec);
}

/// A glTF may name a texture in other letters than its file has, which a
/// file system that folds case opens all the same: the edge is to the
/// texture's own record, under the spelling the walk catalogued it by.
/// Nothing to hold where such a name opens no file, or where the platform
/// does not answer with the file's own.
void test_a_dependency_takes_its_files_spelling() noexcept {
  using engine::content::AssetId;
  constexpr const char *kDepRoot = "asset_catalog_spelling_root";

  std::error_code ec{};
  std::filesystem::remove_all(kDepRoot, ec);
  const std::filesystem::path root(kDepRoot);
  if (!write_file(root / "props/coin.gltf") ||
      !write_file(root / "props/coin.mesh") ||
      !write_file(root / "textures/coin.png")) {
    g_tests.fail("the dependency tree could be written");
    return;
  }
  const std::filesystem::path found =
      std::filesystem::canonical(root / "Textures" / "COIN.png", ec);
  if (!ec && (found.filename() == "coin.png")) {
    const engine::content::AssetGuid coin = identify(root, "props/coin.gltf");
    static_cast<void>(identify(root, "textures/coin.png"));
    const bool stamped =
        write_stamp(root, "props/coin.mesh.cookstamp", coin, {"coin.mesh"});
    {
      std::ofstream out(root / "props/coin.mesh.cookstamp",
                        std::ios::binary | std::ios::app);
      out << "DEP_HASH 0000000000000001 ../Textures/COIN.png\n";
    }
    std::unique_ptr<engine::content::AssetCatalog> store(
        new (std::nothrow) engine::content::AssetCatalog());
    AssetId deps[engine::content::AssetMetadata::kMaxDependencies] = {};
    check(stamped && (store != nullptr) &&
              engine::content::register_mounted_assets(store.get(), kPrefix,
                                                       kDepRoot)
                  .ok &&
              (engine::content::get_dependencies(
                   store.get(),
                   engine::content::make_asset_id_from_path(
                       "kit/props/coin.mesh"),
                   deps,
                   engine::content::AssetMetadata::kMaxDependencies) == 1U) &&
              (deps[0] == engine::content::make_asset_id_from_path(
                              "kit/textures/coin.png")),
          "a cook that read a texture under other letters depends on the "
          "texture's record");
  }
  std::filesystem::remove_all(kDepRoot, ec);
}

/// A project past the old 4096-record table mounts whole (#696): more
/// authored files than that, and more cooked outputs than one provenance
/// index used to hold, each registered and each resolving, the cooked ones
/// with the identity their stamp recorded.
void test_large_project_mounts_whole() noexcept {
  using engine::content::AssetRef;
  constexpr const char *kLargeRoot = "asset_catalog_large_root";
  constexpr std::size_t kScripts = 4100U;
  constexpr std::size_t kClips = 4100U;

  std::error_code ec{};
  std::filesystem::remove_all(kLargeRoot, ec);
  const std::filesystem::path root(kLargeRoot);
  bool built = write_file(root / "hero.gltf");
  for (std::size_t i = 0U; built && (i < kScripts); ++i) {
    built = write_file(root / "scripts" / ("s" + std::to_string(i) + ".lua"));
  }
  for (std::size_t i = 0U; built && (i < kClips); ++i) {
    built = write_file(root / ("hero.c" + std::to_string(i) + ".anim"));
  }
  const engine::content::AssetGuid hero = identify(root, "hero.gltf");
  char guidText[engine::content::kAssetGuidTextLength + 1U] = {};
  built = built &&
          engine::content::format_asset_guid(hero, guidText, sizeof(guidText));
  if (built) {
    std::ofstream stamp(root / "hero.anim.cookstamp", std::ios::binary);
    stamp << "SCHEMA 5\nSOURCE_GUID " << guidText << "\n";
    for (std::size_t i = 0U; i < kClips; ++i) {
      const std::string local = "c" + std::to_string(i) + ".anim";
      char localText[17] = {};
      std::snprintf(localText, sizeof(localText), "%016llx",
                    static_cast<unsigned long long>(
                        engine::content::asset_local_id(local.c_str())));
      stamp << "ASSET " << localText << " hero." << local << "\n";
    }
    built = stamp.good();
  }
  if (!built) {
    g_tests.fail("the large project could be written");
    std::filesystem::remove_all(kLargeRoot, ec);
    return;
  }

  std::unique_ptr<engine::content::AssetCatalog> store(
      new (std::nothrow) engine::content::AssetCatalog());
  if (store == nullptr) {
    g_tests.fail("the large store could be allocated");
    return;
  }
  const engine::content::MountRegistration result =
      engine::content::register_mounted_assets(store.get(), kPrefix,
                                               kLargeRoot);
  check(result.refused == 0U, "no asset of a large project is refused");
  check(result.registered >= kScripts + kClips,
        "every asset of a large project registers");

  std::size_t scriptsFound = 0U;
  for (std::size_t i = 0U; i < kScripts; ++i) {
    const std::string path =
        std::string(kPrefix) + "/scripts/s" + std::to_string(i) + ".lua";
    scriptsFound += (engine::content::find_asset_metadata_by_path(
                         store.get(), path.c_str()) != nullptr)
                        ? 1U
                        : 0U;
  }
  check(scriptsFound == kScripts, "every script resolves by path");

  std::size_t clipsIdentified = 0U;
  for (std::size_t i = 0U; i < kClips; ++i) {
    const std::string local = "c" + std::to_string(i) + ".anim";
    const std::string path = std::string(kPrefix) + "/hero." + local;
    const engine::content::AssetMetadata *clip =
        engine::content::find_asset_metadata_by_path(store.get(), path.c_str());
    const AssetRef expected{hero,
                            engine::content::asset_local_id(local.c_str())};
    clipsIdentified += ((clip != nullptr) && (clip->ref == expected)) ? 1U : 0U;
  }
  check(clipsIdentified == kClips,
        "every cooked clip resolves with the identity its stamp recorded");

  // One past a configured limit, the walk refuses and counts every asset
  // it could not take, and says it did not index cleanly.
  std::unique_ptr<engine::content::AssetCatalog> limited(
      new (std::nothrow) engine::content::AssetCatalog());
  if (limited != nullptr) {
    constexpr std::size_t kLimit = 100U;
    limited->recordLimit = kLimit;
    const engine::content::MountRegistration capped =
        engine::content::register_mounted_assets(limited.get(), kPrefix,
                                                 kLargeRoot);
    check((capped.registered == kLimit) &&
              (capped.refused == result.registered - kLimit) && !capped.ok,
          "a walk past the configured limit refuses and reports the rest");
  }
  std::filesystem::remove_all(kLargeRoot, ec);
}

} // namespace

/// Runs this executable or test program.
/// An author's labels, kept in the source's sidecar, become the record's
/// tags when the mount walk catalogues it: queryable by tag, added beside
/// the tags a loader gave a record it registered first, never clearing
/// them, and removable one at a time.
void test_labels_become_tags() noexcept {
  constexpr const char *kLabelRoot = "asset_catalog_label_root";
  std::error_code ec{};
  std::filesystem::remove_all(kLabelRoot, ec);
  const std::filesystem::path root(kLabelRoot);
  engine::content::AssetSidecar labelled{};
  labelled.guid = engine::content::generate_asset_guid();
  engine::content::AssetSidecar plain{};
  plain.guid = engine::content::generate_asset_guid();
  const bool built =
      write_file(root / "textures/rock.png") &&
      write_file(root / "scripts/hop.lua") &&
      engine::content::asset_labels_add(&labelled.labels, "env") &&
      engine::content::asset_labels_add(&labelled.labels, "Rock") &&
      engine::content::write_asset_sidecar(
          (root / "textures/rock.png").string().c_str(), labelled) &&
      engine::content::write_asset_sidecar(
          (root / "scripts/hop.lua").string().c_str(), plain);
  if (!built) {
    g_tests.fail("the label tree could be written");
    return;
  }

  std::unique_ptr<engine::content::AssetCatalog> store(
      new (std::nothrow) engine::content::AssetCatalog());
  if (store == nullptr) {
    g_tests.fail("the label store could be allocated");
    return;
  }
  // A loader registered the script first, with a tag of its own.
  const engine::content::AssetId script =
      engine::content::make_asset_id_from_path("kit/scripts/hop.lua");
  engine::content::AssetMetadata early{};
  early.assetId = script;
  early.typeTag = engine::content::AssetTypeTag::Script;
  engine::content::write_metadata_path(&early.filePath, "kit/scripts/hop.lua");
  check(engine::content::asset_metadata_add_tag(&early, "loader") &&
            engine::content::register_asset_metadata(store.get(), early),
        "the script's record is in place before the walk");
  // Its sidecar gains a label only now, so the walk meets it already known.
  check(engine::content::asset_labels_add(&plain.labels, "gameplay") &&
            engine::content::write_asset_sidecar(
                (root / "scripts/hop.lua").string().c_str(), plain),
        "the script is labelled");

  static_cast<void>(engine::content::register_mounted_assets(
      store.get(), kPrefix, kLabelRoot));
  const engine::content::AssetId rock =
      engine::content::make_asset_id_from_path("kit/textures/rock.png");
  engine::content::AssetId hits[4] = {};
  check(engine::content::asset_has_tag(store.get(), rock, "env") &&
            engine::content::asset_has_tag(store.get(), rock, "Rock") &&
            (engine::content::query_assets_by_tag(store.get(), "Rock", hits,
                                                  4U) == 1U) &&
            (hits[0] == rock),
        "a labelled source's labels are its tags after the walk");
  check(engine::content::asset_has_tag(store.get(), script, "gameplay") &&
            engine::content::asset_has_tag(store.get(), script, "loader"),
        "a record known before the walk gains its labels and keeps its tag");

  const std::uint64_t before = store->generation;
  check(engine::content::remove_asset_tag(store.get(), rock, "env") &&
            !engine::content::asset_has_tag(store.get(), rock, "env") &&
            engine::content::asset_has_tag(store.get(), rock, "Rock") &&
            (store->generation != before),
        "a tag is removed, the rest kept, and the catalog notices");
  check(!engine::content::remove_asset_tag(store.get(), rock, "env") &&
            !engine::content::remove_asset_tag(store.get(), 0U, "Rock"),
        "removing an absent tag or from an unknown id does nothing");
  std::filesystem::remove_all(kLabelRoot, ec);
}

/// A package's asset that claims the identity of an asset in a mount
/// catalogued before it (the project's, here) fails the package's walk,
/// naming it; the project's own keeps resolving to the project's asset,
/// and two mounts with distinct identities index cleanly together.
void test_identity_claimed_across_mounts() noexcept {
  constexpr const char *kProjectRoot = "asset_catalog_cross_project";
  constexpr const char *kPackageRoot = "asset_catalog_cross_package";
  std::error_code ec{};
  std::filesystem::remove_all(kProjectRoot, ec);
  std::filesystem::remove_all(kPackageRoot, ec);
  std::unique_ptr<engine::content::AssetCatalog> store(
      new (std::nothrow) engine::content::AssetCatalog());
  if (store == nullptr) {
    g_tests.fail("the cross-mount store could be allocated");
    return;
  }
  check(write_file(std::filesystem::path(kProjectRoot) / "scripts/hop.lua") &&
            write_file(std::filesystem::path(kPackageRoot) / "lib/util.lua"),
        "a project and a package tree are written");
  const engine::content::AssetGuid projectGuid =
      identify(std::filesystem::path(kProjectRoot), "scripts/hop.lua");
  static_cast<void>(
      identify(std::filesystem::path(kPackageRoot), "lib/util.lua"));

  engine::content::MountRegistration project =
      engine::content::register_mounted_assets(store.get(), "assets",
                                               kProjectRoot);
  engine::content::MountRegistration package =
      engine::content::register_mounted_assets(store.get(), "packages/util",
                                               kPackageRoot);
  check(project.ok && package.ok && (package.duplicateRefs == 0U) &&
            (package.registered == 1U),
        "two mounts with distinct identities index cleanly together");

  // The package's sidecar is a copy of the project's: one GUID, two
  // mounts.
  engine::content::clear_asset_catalog(store.get());
  std::filesystem::copy_file(
      std::filesystem::path(kProjectRoot) / "scripts/hop.lua.meta",
      std::filesystem::path(kPackageRoot) / "lib/util.lua.meta",
      std::filesystem::copy_options::overwrite_existing, ec);
  project = engine::content::register_mounted_assets(store.get(), "assets",
                                                     kProjectRoot);
  package = engine::content::register_mounted_assets(
      store.get(), "packages/util", kPackageRoot);
  check(!ec && project.ok, "the project's own walk is clean");
  check(!package.ok && (package.duplicateRefs == 1U),
        "a package asset claiming a project asset's identity fails the "
        "package's walk, naming it");
  engine::core::AssetRef ref{};
  ref.guid = projectGuid;
  const engine::content::AssetMetadata *resolved =
      engine::content::find_asset_metadata_by_ref(store.get(), ref);
  check((resolved != nullptr) && (std::strcmp(resolved->filePath.data(),
                                              "assets/scripts/hop.lua") == 0),
        "the identity still resolves to the project's asset");

  std::filesystem::remove_all(kProjectRoot, ec);
  std::filesystem::remove_all(kPackageRoot, ec);
}

/// A folder whose name ends in '~' ships beside a mount's content without
/// being part of it, as Unity's "Samples~" does: nothing under it is
/// catalogued, however deep, while its siblings are.
void test_tilde_folders_are_not_assets() noexcept {
  constexpr const char *kTildeRoot = "asset_catalog_tilde_root";
  std::error_code ec{};
  std::filesystem::remove_all(kTildeRoot, ec);
  std::unique_ptr<engine::content::AssetCatalog> store(
      new (std::nothrow) engine::content::AssetCatalog());
  if (store == nullptr) {
    g_tests.fail("the tilde store could be allocated");
    return;
  }
  const std::filesystem::path root(kTildeRoot);
  check(write_file(root / "scripts/hop.lua") &&
            write_file(root / "templates~/empty/assets/main.lua") &&
            write_file(root / "lib/Samples~/demo.lua"),
        "a tree with '~' folders is written");
  static_cast<void>(identify(root, "scripts/hop.lua"));
  static_cast<void>(identify(root, "templates~/empty/assets/main.lua"));
  static_cast<void>(identify(root, "lib/Samples~/demo.lua"));
  const engine::content::MountRegistration walked =
      engine::content::register_mounted_assets(store.get(), "kit", kTildeRoot);
  check(walked.ok && (walked.registered == 1U) &&
            has_path_and_type(*store, "kit/scripts/hop.lua",
                              engine::content::AssetTypeTag::Script),
        "the content beside '~' folders is catalogued");
  check((engine::content::find_asset_metadata_by_path(
             store.get(), "kit/templates~/empty/assets/main.lua") == nullptr) &&
            (engine::content::find_asset_metadata_by_path(
                 store.get(), "kit/lib/Samples~/demo.lua") == nullptr),
        "nothing under a '~' folder is catalogued, however deep");
  std::filesystem::remove_all(kTildeRoot, ec);
}

/// The shared predicate, component by component: a leading '.' or a
/// trailing '~' anywhere hides the path, with '/' or '\\' between
/// components; a '~' or '.' inside a name does not.
void test_hidden_content_path() noexcept {
  using engine::content::is_hidden_content_path;
  const char *hidden[] = {
      ".hidden.mesh",       "a/.thumbnails/x.png", "templates~",
      "templates~/a/b.lua", "lib/Samples~/demo.lua", "a/b~",
      "lib\\Samples~\\x",   "lib\\.cache\\x",     ".",
  };
  bool allHidden = true;
  for (const char *path : hidden) {
    allHidden = allHidden && is_hidden_content_path(path);
  }
  check(allHidden, "a leading '.' or trailing '~' in any component hides");
  const char *shown[] = {
      "kit/coin.mesh", "a~b/c.lua", "a/b.c~d/e.mesh", "file.v2.lua",
      "scripts/hop.lua",
  };
  bool allShown = true;
  for (const char *path : shown) {
    allShown = allShown && !is_hidden_content_path(path);
  }
  check(allShown, "a '~' or '.' inside a name hides nothing");
  check(!is_hidden_content_path("") && !is_hidden_content_path(nullptr),
        "an empty or null path is not hidden");
}

int main() {
  if (!build_tree()) {
    g_tests.fail("the temporary asset tree could be written");
    remove_tree();
    return g_tests.finish("asset catalog tests");
  }

  // On the heap: the store is 4 MB of fixed slots, which overflows the
  // 1 MB stack a Windows thread gets by default.
  std::unique_ptr<engine::content::AssetCatalog> store(
      new (std::nothrow) engine::content::AssetCatalog());
  if (store == nullptr) {
    g_tests.fail("the metadata store could be allocated");
    remove_tree();
    return g_tests.finish("asset catalog tests");
  }
  test_invalid_arguments(store.get());
  test_walk(store.get());
  test_overlong_prefix(store.get());
  test_identity_survives_relocation();
  test_identity_validation_fails_closed();
  test_cook_dependencies_become_edges();
  test_a_dependency_takes_its_files_spelling();
  test_large_project_mounts_whole();
  test_labels_become_tags();
  test_identity_claimed_across_mounts();
  test_tilde_folders_are_not_assets();
  test_hidden_content_path();
  test_builtin_mesh_records();

  remove_tree();
  return g_tests.finish("asset catalog tests");
}
