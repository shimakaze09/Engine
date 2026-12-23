// Verifies which name a renamed source's cooked outputs take (#1637), asked
// of runtime::relocate_moved_assets and runtime::moved_asset_path over a
// catalog of records alone: each keeps the part of its name that its local id
// is made of, dots and all, after the source's new stem. What came before that
// part does not matter: it is not the source's name once that was renamed
// outside the engine, and may have a dot of its own. A move to another folder
// keeps every name. An output of another source, one in another folder, and
// one whose name does not tell what it is stay where they are, the last named
// in a warning.

#include "engine/content/asset_catalog.h"
#include "engine/content/asset_identity.h"
#include "engine/content/asset_type_table.h"
#include "engine/core/logging.h"
#include "engine/runtime/asset_relocation.h"

#include "../test_harness.h"

#include <cstdio>
#include <cstring>
#include <memory>
#include <new>
#include <string>

namespace {

namespace ct = engine::content;
namespace rt = engine::runtime;

engine::tests::TestContext g_tests{};

constexpr engine::core::AssetGuid kStatue{1U, 2U};
constexpr engine::core::AssetGuid kOther{3U, 4U};

/// The catalog a check fills, and the last warning of its run.
struct Fixture final {
  std::unique_ptr<ct::AssetCatalog> catalog{new (std::nothrow)
                                                ct::AssetCatalog()};
  char warning[512] = {};
};

void keep_warning(engine::core::LogLevel level, const char * /*channel*/,
                  const char *message, void *userData) noexcept {
  if (level == engine::core::LogLevel::Warning) {
    Fixture &fixture = *static_cast<Fixture *>(userData);
    std::snprintf(fixture.warning, sizeof(fixture.warning), "%s", message);
  }
}

/// Records the output `subName` of `source` at `path`.
ct::AssetId add(Fixture &fixture, const char *path,
                const engine::core::AssetGuid &source, const char *subName) {
  ct::AssetMetadata record{};
  record.assetId = ct::asset_id_for_path(fixture.catalog.get(), path);
  record.typeTag = ct::classify_asset_path(path).tag;
  record.ref = engine::core::AssetRef{source, ct::asset_local_id(subName)};
  ct::write_metadata_path(&record.filePath, path);
  g_tests.check(ct::register_asset_metadata(fixture.catalog.get(), record),
                path);
  return record.assetId;
}

std::string path_of(const Fixture &fixture, ct::AssetId id) {
  const ct::AssetMetadata *record =
      ct::find_asset_metadata(fixture.catalog.get(), id);
  return (record != nullptr) ? record->filePath.data() : "";
}

/// Where `move` puts the asset at `path`; "" when it does not carry it.
std::string moved(const Fixture &fixture, const rt::AssetMove &move,
                  const char *path) {
  char now[260] = {};
  return rt::moved_asset_path(*fixture.catalog, move, path, now, sizeof(now))
             ? now
             : "";
}

void check_rename(Fixture &fixture) {
  // The source was figure.gltf when these were cooked.
  const ct::AssetId mesh =
      add(fixture, "assets/props/figure.mesh", kStatue, "mesh");
  const ct::AssetId clip =
      add(fixture, "assets/props/figure.v2.walk.anim", kStatue, "v2.walk.anim");
  const ct::AssetId other =
      add(fixture, "assets/props/crate.mesh", kOther, "mesh");
  const ct::AssetId elsewhere =
      add(fixture, "assets/kit/figure.prefab", kStatue, "prefab");
  const ct::AssetId unnamed =
      add(fixture, "assets/props/figure.idle.anim", kStatue, "stand.anim");
  const rt::AssetMove rename{"assets/props/statue.gltf",
                             "assets/props/bust.v3.gltf", kStatue, false};
  g_tests.check(
      moved(fixture, rename, "assets/props/figure.mesh") ==
              "assets/props/bust.v3.mesh" &&
          moved(fixture, rename, "assets/props/figure.v2.walk.anim") ==
              "assets/props/bust.v3.v2.walk.anim",
      "a document's path to each output is asked after its source's new name");
  g_tests.check(moved(fixture, rename, "assets/props/crate.mesh").empty() &&
                    moved(fixture, rename, "assets/kit/figure.prefab").empty(),
                "another source's output, or one elsewhere, is not carried");

  const rt::AssetRelocationReport report =
      rt::relocate_moved_assets(fixture.catalog.get(), nullptr, rename);
  g_tests.check((report.relocated == 2U) && (report.refused == 1U),
                "both outputs follow and the one that cannot is refused");
  g_tests.check(
      (path_of(fixture, mesh) == "assets/props/bust.v3.mesh") &&
          (path_of(fixture, clip) == "assets/props/bust.v3.v2.walk.anim"),
      "each record is at its output's new name");
  g_tests.check((path_of(fixture, other) == "assets/props/crate.mesh") &&
                    (path_of(fixture, elsewhere) == "assets/kit/figure.prefab"),
                "the others stay");
  g_tests.check(
      (path_of(fixture, unnamed) == "assets/props/figure.idle.anim") &&
          (std::strstr(fixture.warning,
                       "does not tell which of its source's outputs it is); "
                       "it is found again when the project is next opened") !=
           nullptr),
      "an output whose name says nothing stays, with a warning");
}

/// figure.gltf was called figure.old.gltf when these were cooked.
void check_dotted_set(Fixture &fixture) {
  const ct::AssetId mesh =
      add(fixture, "assets/props/figure.old.mesh", kStatue, "mesh");
  const ct::AssetId clip =
      add(fixture, "assets/props/figure.old.walk.anim", kStatue, "walk.anim");
  const rt::AssetMove rename{"assets/props/figure.gltf",
                             "assets/props/bust.gltf", kStatue, false};
  const rt::AssetRelocationReport report =
      rt::relocate_moved_assets(fixture.catalog.get(), nullptr, rename);
  g_tests.check((report.relocated == 2U) && (report.refused == 0U) &&
                    (path_of(fixture, mesh) == "assets/props/bust.mesh") &&
                    (path_of(fixture, clip) == "assets/props/bust.walk.anim"),
                "a set with a dot in its own name takes the new one whole");
}

void check_move(Fixture &fixture) {
  const ct::AssetId mesh =
      add(fixture, "assets/props/figure.mesh", kStatue, "mesh");
  const rt::AssetMove move{"assets/props/statue.gltf", "assets/art/statue.gltf",
                           kStatue, false};
  const rt::AssetRelocationReport report =
      rt::relocate_moved_assets(fixture.catalog.get(), nullptr, move);
  g_tests.check((report.relocated == 1U) && (report.refused == 0U) &&
                    (path_of(fixture, mesh) == "assets/art/figure.mesh"),
                "a moved source's output keeps the name it has");
}

/// Runs `check` on a catalog of its own.
void run(void (*check)(Fixture &)) {
  Fixture fixture{};
  if (fixture.catalog == nullptr) {
    g_tests.fail("allocate a catalog");
    return;
  }
  g_tests.check(engine::core::log_register_sink(&keep_warning, &fixture),
                "watch the log");
  check(fixture);
  engine::core::log_unregister_sink(&keep_warning, &fixture);
}

} // namespace

int main() {
  g_tests.check(engine::core::initialize_logging(), "start logging");
  run(&check_rename);
  run(&check_dotted_set);
  run(&check_move);
  engine::core::shutdown_logging();
  return g_tests.finish("asset relocation tests");
}
