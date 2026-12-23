// Verifies the cooked-asset generation gate (audit #211) through the
// production mesh loader: a .cookstamp whose output manifest contradicts
// the files on disk (hash mismatch, missing essential output, malformed
// manifest line) rejects the load, presentation-only thumbnail drift and
// never-certified assets (no stamp, pre-manifest stamp) stay loadable,
// verdicts cache until the stamp changes (so a recook revalidates) or the
// test-only reset, a stamp from another tool version or a newer stamp
// schema rejects even with intact outputs (#424), a schema-4 manifest resolves
// relative to its stamp from any working directory and never outside it, a
// non-regular file is refused without being opened (#527), a stamp whose
// lines end in CR LF certifies exactly what its LF form does, a stamp of any
// length is read to its end, a set renamed outside the engine, whole or but for
// one file, is checked where its files are now, its meshes against their own
// source (#1637), and a document a cook made beside its mesh, which its author
// may change or delete, never makes the mesh refuse to load (#1644).

#include <array>
#include <chrono>
#include <cstddef>
#include <cstdint>
#include <cstdio>
#include <cstring>
#include <filesystem>
#include <string>
#ifndef _WIN32
#include <sys/stat.h>
#endif

#include "../cook_fixture.h"
#include "engine/content/asset_staleness.h"
#include "engine/content/cook_contract.h"
#include "engine/core/hash.h"
#include "engine/core/logging.h"
#include "engine/core/mesh_asset.h"
#include "engine/renderer/mesh_loader.h"
#include "engine/renderer/render_device.h"

#include "../fake_render_device.h"

namespace {

using engine::tests::hash_file;
using engine::tests::open_file_for_write;
using engine::tests::remove_with_stamp;
using engine::tests::write_bytes;
using engine::tests::write_stamp;
using engine::tests::write_stamp_text;
using engine::tests::write_valid_mesh;

/// Loads through the production loader; true on accepted load.
bool load_mesh(const char *path) noexcept {
  engine::renderer::CpuMeshData data{};
  return engine::renderer::load_mesh_data_from_file(path, &data);
}

/// An intact certified generation (mesh + meta listed with true hashes)
/// loads; the same stamp with the mesh bytes changed afterwards rejects
/// both the validator and the production load, and the rejection verdict
/// caches until the test-only reset revalidates the repaired state.
int check_certified_and_mixed_generation() {
  constexpr const char *kMesh = "gen_check_certified.mesh";
  constexpr const char *kMeta = "gen_check_certified.mesh.cookmeta";
  remove_with_stamp(kMesh);
  static_cast<void>(std::remove(kMeta));

  const char metaText[] = "{}";
  if (!write_valid_mesh(kMesh) ||
      !write_bytes(kMeta, metaText, sizeof(metaText) - 1U)) {
    return 500;
  }
  std::uint64_t meshHash = 0ULL;
  std::uint64_t metaHash = 0ULL;
  if (!hash_file(kMesh, &meshHash) || !hash_file(kMeta, &metaHash)) {
    return 501;
  }
  char outputs[512] = {};
  std::snprintf(outputs, sizeof(outputs),
                "OUTPUT %016llx %s\nOUTPUT %016llx %s\n",
                static_cast<unsigned long long>(meshHash), kMesh,
                static_cast<unsigned long long>(metaHash), kMeta);
  if (!write_stamp(kMesh, outputs)) {
    return 502;
  }
  if (!engine::content::cooked_asset_generation_ok(kMesh) ||
      !load_mesh(kMesh)) {
    return 503; // an intact certified generation must load
  }

  // Simulate an interrupted recook: a different but individually valid
  // mesh beside the old stamp — only the generation check can tell the
  // mix apart, the decoder alone would accept it.
  engine::content::reset_cooked_asset_stale_warnings();
  engine::core::MeshAssetHeader header{};
  header.magic = engine::core::kMeshAssetMagic;
  header.version = engine::core::kMeshAssetVersion;
  header.vertexCount = 1U;
  header.indexCount = 0U;
  const std::array<float, 6U> recookedVertex = {9.0F, 9.0F, 9.0F,
                                                0.0F, 1.0F, 0.0F};
  FILE *recookFile = nullptr;
  if (!open_file_for_write(kMesh, &recookFile) || (recookFile == nullptr)) {
    return 504;
  }
  bool recookOk = std::fwrite(&header, sizeof(header), 1U, recookFile) == 1U;
  recookOk = recookOk && (std::fwrite(recookedVertex.data(), sizeof(float),
                                      recookedVertex.size(), recookFile) ==
                          recookedVertex.size());
  if ((std::fclose(recookFile) != 0) || !recookOk) {
    return 504;
  }
  if (engine::content::cooked_asset_generation_ok(kMesh)) {
    return 505; // hash-contradicted essential output must reject
  }
  if (load_mesh(kMesh)) {
    return 506; // the production load must refuse the mixed generation
  }

  // The verdict is cached: repairing the disk state alone changes nothing
  // until the session cache resets.
  if (!write_valid_mesh(kMesh)) {
    return 507;
  }
  if (engine::content::cooked_asset_generation_ok(kMesh)) {
    return 508;
  }
  engine::content::reset_cooked_asset_stale_warnings();
  if (!engine::content::cooked_asset_generation_ok(kMesh) ||
      !load_mesh(kMesh)) {
    return 509; // repaired generation revalidates after reset
  }

  remove_with_stamp(kMesh);
  static_cast<void>(std::remove(kMeta));
  return 0;
}

/// A recook is checked afresh, with no reset (#571). Verdicts were cached
/// per path for the whole session, rejections included, so an asset
/// recooked while the editor ran stayed rejected until a restart. The
/// cache is keyed by the stamp's content and write now, and a recook
/// always rewrites it.
int check_recook_revalidates_without_reset() {
  constexpr const char *kMesh = "gen_check_recook.mesh";
  remove_with_stamp(kMesh);
  engine::content::reset_cooked_asset_stale_warnings();
  if (!write_valid_mesh(kMesh) ||
      !engine::tests::write_certifying_stamp(kMesh)) {
    return 520;
  }
  if (!engine::content::cooked_asset_generation_ok(kMesh)) {
    return 521;
  }

  // An interrupted recook: new bytes under the old stamp are rejected once
  // checked (the reset only clears the OK verdict cached for the intact
  // bytes, which that unchanged stamp would otherwise keep serving).
  engine::content::reset_cooked_asset_stale_warnings();
  const char torn[] = "not the certified bytes";
  if (!write_bytes(kMesh, torn, sizeof(torn) - 1U) ||
      engine::content::cooked_asset_generation_ok(kMesh)) {
    remove_with_stamp(kMesh);
    return 522;
  }

  // The recook completes: a valid mesh and a stamp certifying it -- the
  // very text the first cook wrote, since the bytes are the same. What
  // differs is when it was written; the file clock is too coarse to see
  // two writes a moment apart, so the later write is stated, not waited
  // for.
  if (!write_valid_mesh(kMesh) ||
      !engine::tests::write_certifying_stamp(kMesh)) {
    remove_with_stamp(kMesh);
    return 523;
  }
  const std::filesystem::path stampPath("gen_check_recook.mesh.cookstamp");
  std::error_code timeError;
  const auto written = std::filesystem::last_write_time(stampPath, timeError);
  if (!timeError) {
    std::filesystem::last_write_time(
        stampPath, written + std::chrono::seconds(5), timeError);
  }
  if (timeError) {
    remove_with_stamp(kMesh);
    return 525;
  }
  const bool accepted =
      engine::content::cooked_asset_generation_ok(kMesh) && load_mesh(kMesh);
  remove_with_stamp(kMesh);
  return accepted ? 0 : 524;
}

/// A stamp listing an essential output that no longer exists rejects.
int check_missing_essential_output_rejects() {
  constexpr const char *kMesh = "gen_check_missing.mesh";
  remove_with_stamp(kMesh);
  if (!write_valid_mesh(kMesh)) {
    return 520;
  }
  std::uint64_t meshHash = 0ULL;
  if (!hash_file(kMesh, &meshHash)) {
    return 521;
  }
  char outputs[512] = {};
  std::snprintf(outputs, sizeof(outputs),
                "OUTPUT %016llx %s\nOUTPUT %016llx %s\n",
                static_cast<unsigned long long>(meshHash), kMesh,
                static_cast<unsigned long long>(meshHash),
                "gen_check_missing.mesh.hull");
  if (!write_stamp(kMesh, outputs)) {
    return 522;
  }
  const int result = (!engine::content::cooked_asset_generation_ok(kMesh) &&
                      !load_mesh(kMesh))
                         ? 0
                         : 523;
  remove_with_stamp(kMesh);
  return result;
}

/// A malformed OUTPUT manifest line is a torn commit marker and rejects.
int check_malformed_manifest_rejects() {
  constexpr const char *kMesh = "gen_check_malformed.mesh";
  remove_with_stamp(kMesh);
  if (!write_valid_mesh(kMesh) || !write_stamp(kMesh, "OUTPUT nonsense\n")) {
    return 530;
  }
  const int result = (!engine::content::cooked_asset_generation_ok(kMesh) &&
                      !load_mesh(kMesh))
                         ? 0
                         : 531;
  remove_with_stamp(kMesh);
  return result;
}

/// Missing and drifted thumbnails only warn: presentation outputs under
/// .thumbnails/ never brick the asset.
int check_thumbnail_drift_stays_loadable() {
  constexpr const char *kMesh = "gen_check_thumb.mesh";
  remove_with_stamp(kMesh);
  if (!write_valid_mesh(kMesh)) {
    return 540;
  }
  std::uint64_t meshHash = 0ULL;
  if (!hash_file(kMesh, &meshHash)) {
    return 541;
  }
  char outputs[512] = {};
  std::snprintf(outputs, sizeof(outputs),
                "OUTPUT %016llx %s\n"
                "OUTPUT 00000000000000ff gen_thumbs/.thumbnails/absent.png\n",
                static_cast<unsigned long long>(meshHash), kMesh);
  if (!write_stamp(kMesh, outputs)) {
    return 542;
  }
  const int result = (engine::content::cooked_asset_generation_ok(kMesh) &&
                      load_mesh(kMesh))
                         ? 0
                         : 543;
  remove_with_stamp(kMesh);
  return result;
}

/// A current-schema stamp that declares no TOOL_VERSION certifies nothing
/// (#571): only a pre-manifest schema predates the line.
int check_stamp_without_tool_version_rejects() {
  constexpr const char *kMesh = "gen_check_no_tool_version.mesh";
  remove_with_stamp(kMesh);
  if (!write_valid_mesh(kMesh)) {
    return 580;
  }
  std::uint64_t meshHash = 0ULL;
  if (!hash_file(kMesh, &meshHash)) {
    return 581;
  }
  char text[1024] = {};
  std::snprintf(text, sizeof(text),
                "SCHEMA %u\nSOURCE_HASH 0000000000000001\n"
                "IMPORT_HASH 0000000000000002\nPLATFORM TestPlat\n"
                "OUTPUT %016llx %s\n",
                static_cast<unsigned int>(engine::content::kCookStampSchema),
                static_cast<unsigned long long>(meshHash), kMesh);
  if (!write_stamp_text(kMesh, text)) {
    return 582;
  }
  const int result =
      (engine::content::cooked_asset_generation_ok(kMesh) || load_mesh(kMesh))
          ? 583
          : 0;
  remove_with_stamp(kMesh);
  engine::content::reset_cooked_asset_stale_warnings();
  return result;
}

/// A model of thousands of parts has a stamp of over a megabyte: what its
/// last line certifies counts as what its first does.
int check_long_manifest_is_read_whole() {
  constexpr const char *kMesh = "gen_check_long.mesh";
  remove_with_stamp(kMesh);
  if (!write_valid_mesh(kMesh)) {
    return 590;
  }
  std::uint64_t meshHash = 0ULL;
  if (!hash_file(kMesh, &meshHash)) {
    return 591;
  }
  char line[96] = {};
  std::snprintf(line, sizeof(line), "SCHEMA %u\nTOOL_VERSION %u\n",
                static_cast<unsigned int>(engine::content::kCookStampSchema),
                static_cast<unsigned int>(engine::content::kCookToolVersion));
  std::string text = line;
  const std::string asset =
      "ASSET 0000000000000001 " + std::string(200U, 'p') + ".mesh\n";
  while (text.size() < (3U * 1024U * 1024U)) {
    text += asset;
  }
  int result = 0;
  for (const std::uint64_t hash : {meshHash, meshHash + 1U}) {
    std::snprintf(line, sizeof(line), "OUTPUT %016llx %s\n",
                  static_cast<unsigned long long>(hash), kMesh);
    if (!write_stamp_text(kMesh, (text + line).c_str())) {
      result = 592;
      break;
    }
    engine::content::reset_cooked_asset_stale_warnings();
    if (load_mesh(kMesh) != (hash == meshHash)) {
      result = (hash == meshHash) ? 593 : 594;
      break;
    }
  }
  remove_with_stamp(kMesh);
  engine::content::reset_cooked_asset_stale_warnings();
  return result;
}

/// Never-certified content stays loadable: no stamp at all, and a
/// pre-manifest stamp with no OUTPUT lines.
int check_uncertified_assets_stay_loadable() {
  constexpr const char *kNoStamp = "gen_check_nostamp.mesh";
  constexpr const char *kLegacy = "gen_check_legacy.mesh";
  remove_with_stamp(kNoStamp);
  remove_with_stamp(kLegacy);
  if (!write_valid_mesh(kNoStamp) || !write_valid_mesh(kLegacy) ||
      !write_stamp(kLegacy, "")) {
    return 550;
  }
  int result = 0;
  if (!engine::content::cooked_asset_generation_ok(kNoStamp) ||
      !load_mesh(kNoStamp)) {
    result = 551;
  } else if (!engine::content::cooked_asset_generation_ok(kLegacy) ||
             !load_mesh(kLegacy)) {
    result = 552;
  }
  remove_with_stamp(kNoStamp);
  remove_with_stamp(kLegacy);
  return result;
}

/// A stamp whose contract lines disagree with this build certifies
/// nothing (#424): a TOOL_VERSION other than the one the build was cooked
/// against, or a SCHEMA newer than the reader, rejects the load even when
/// every listed output hash is intact; a pre-manifest SCHEMA 2 stamp
/// without a TOOL_VERSION line stays on the legacy accept path.
int check_foreign_contract_rejects() {
  constexpr const char *kMesh = "gen_check_contract.mesh";
  remove_with_stamp(kMesh);
  if (!write_valid_mesh(kMesh)) {
    return 560;
  }
  std::uint64_t meshHash = 0ULL;
  if (!hash_file(kMesh, &meshHash)) {
    return 561;
  }

  char text[1024] = {};
  std::snprintf(text, sizeof(text),
                "SCHEMA %u\nTOOL_VERSION %u\nSOURCE_HASH 0000000000000001\n"
                "IMPORT_HASH 0000000000000002\nPLATFORM TestPlat\n"
                "OUTPUT %016llx %s\n",
                static_cast<unsigned int>(engine::content::kCookStampSchema),
                static_cast<unsigned int>(engine::content::kCookToolVersion -
                                          1U),
                static_cast<unsigned long long>(meshHash), kMesh);
  if (!write_stamp_text(kMesh, text)) {
    return 562;
  }
  if (engine::content::cooked_asset_generation_ok(kMesh) || load_mesh(kMesh)) {
    remove_with_stamp(kMesh);
    return 563; // another tool version's cook must be refused
  }

  engine::content::reset_cooked_asset_stale_warnings();
  std::snprintf(text, sizeof(text),
                "SCHEMA %u\nTOOL_VERSION %u\nSOURCE_HASH 0000000000000001\n"
                "IMPORT_HASH 0000000000000002\nPLATFORM TestPlat\n"
                "OUTPUT %016llx %s\n",
                static_cast<unsigned int>(engine::content::kCookStampSchema +
                                          1U),
                static_cast<unsigned int>(engine::content::kCookToolVersion),
                static_cast<unsigned long long>(meshHash), kMesh);
  if (!write_stamp_text(kMesh, text)) {
    return 564;
  }
  if (engine::content::cooked_asset_generation_ok(kMesh) || load_mesh(kMesh)) {
    remove_with_stamp(kMesh);
    return 565; // a newer stamp schema must be refused
  }

  engine::content::reset_cooked_asset_stale_warnings();
  if (!write_stamp_text(kMesh, "SCHEMA 2\nSOURCE_HASH 0000000000000001\n"
                               "IMPORT_HASH 0000000000000002\n")) {
    return 566;
  }
  if (!engine::content::cooked_asset_generation_ok(kMesh) ||
      !load_mesh(kMesh)) {
    remove_with_stamp(kMesh);
    return 567; // pre-manifest legacy stamps stay loadable
  }

  engine::content::reset_cooked_asset_stale_warnings();
  std::snprintf(text, sizeof(text),
                "SCHEMA %u\nTOOL_VERSION %u\nSOURCE_HASH 0000000000000001\n"
                "IMPORT_HASH 0000000000000002\nPLATFORM TestPlat\n"
                "OUTPUT %016llx %s\n",
                static_cast<unsigned int>(engine::content::kCookStampSchema),
                static_cast<unsigned int>(engine::content::kCookToolVersion),
                static_cast<unsigned long long>(meshHash), kMesh);
  if (!write_stamp_text(kMesh, text)) {
    return 568;
  }
  if (!engine::content::cooked_asset_generation_ok(kMesh) ||
      !load_mesh(kMesh)) {
    remove_with_stamp(kMesh);
    return 569; // the current contract still loads
  }

  remove_with_stamp(kMesh);
  return 0;
}


/// EXPECTATION (#527): a schema-4 manifest names its outputs relative to
/// the stamp, so the certified asset loads from any working directory
/// through its absolute path; a manifest naming a path that leaves the
/// stamp's directory is corrupt and rejects even when the file it points
/// at is intact. On base the recorded path was opened relative to the
/// process working directory and the stamp certified nothing elsewhere.
int check_relative_manifest_loads_from_any_cwd() {
  constexpr const char *kDir = "gen_check_cwd";
  constexpr const char *kElsewhere = "gen_check_elsewhere";
  std::error_code ec{};
  std::filesystem::remove_all(kDir, ec);
  std::filesystem::remove_all(kElsewhere, ec);
  std::filesystem::create_directories(kDir, ec);
  std::filesystem::create_directories(kElsewhere, ec);
  const std::string mesh = std::string(kDir) + "/rel.mesh";
  const std::string victim = "gen_check_victim.mesh";
  if (ec || !write_valid_mesh(mesh.c_str()) ||
      !write_valid_mesh(victim.c_str())) {
    return 570;
  }
  std::uint64_t meshHash = 0ULL;
  if (!hash_file(mesh.c_str(), &meshHash)) {
    return 571;
  }
  char outputs[512] = {};
  std::snprintf(outputs, sizeof(outputs), "OUTPUT %016llx rel.mesh\n",
                static_cast<unsigned long long>(meshHash));
  if (!write_stamp(mesh.c_str(), outputs)) {
    return 572;
  }
  const std::filesystem::path home = std::filesystem::current_path(ec);
  const std::string absMesh = std::filesystem::absolute(mesh, ec).string();
  std::filesystem::current_path(std::filesystem::path(kElsewhere), ec);
  if (ec) {
    return 573;
  }
  engine::content::reset_cooked_asset_stale_warnings();
  const bool okElsewhere =
      engine::content::cooked_asset_generation_ok(absMesh.c_str()) &&
      load_mesh(absMesh.c_str());
  std::filesystem::current_path(home, ec);
  int result = 0;
  if (!okElsewhere) {
    std::fprintf(stderr, "certified asset did not load from another "
                         "working directory\n");
    result = 574;
  }

  // An escaping entry rejects even though the victim it names is intact.
  if (result == 0) {
    engine::content::reset_cooked_asset_stale_warnings();
    std::snprintf(outputs, sizeof(outputs),
                  "OUTPUT %016llx rel.mesh\nOUTPUT %016llx ../%s\n",
                  static_cast<unsigned long long>(meshHash),
                  static_cast<unsigned long long>(meshHash), victim.c_str());
    if (!write_stamp(mesh.c_str(), outputs)) {
      result = 575;
    } else if (engine::content::cooked_asset_generation_ok(mesh.c_str()) ||
               load_mesh(mesh.c_str())) {
      std::fprintf(stderr, "a manifest leaving the stamp directory was "
                           "accepted\n");
      result = 576;
    }
  }
  remove_with_stamp(mesh.c_str());
  static_cast<void>(std::remove(victim.c_str()));
  std::filesystem::remove_all(kDir, ec);
  std::filesystem::remove_all(kElsewhere, ec);
  return result;
}

/// EXPECTATION (#527): a stamp or sidecar naming something that is not
/// a regular file is refused without opening it, so the load path can
/// never block on a device or FIFO. On base hash_file_bytes opened the
/// FIFO and waited for a writer forever.
int check_non_regular_files_are_refused_promptly() {
#ifdef _WIN32
  return 0;
#else
  constexpr const char *kMesh = "gen_check_fifo.mesh";
  constexpr const char *kFifo = "gen_check_fifo.mesh.hull";
  constexpr const char *kMeta = "gen_check_fifo.mesh.cookmeta";
  remove_with_stamp(kMesh);
  static_cast<void>(std::remove(kFifo));
  static_cast<void>(std::remove(kMeta));
  if (!write_valid_mesh(kMesh) || (mkfifo(kFifo, 0600) != 0)) {
    return 580;
  }
  std::uint64_t meshHash = 0ULL;
  if (!hash_file(kMesh, &meshHash)) {
    return 581;
  }
  char outputs[512] = {};
  std::snprintf(outputs, sizeof(outputs),
                "OUTPUT %016llx %s\nOUTPUT 0000000000000001 %s\n",
                static_cast<unsigned long long>(meshHash), kMesh, kFifo);
  int result = 0;
  if (!write_stamp(kMesh, outputs)) {
    result = 582;
  } else if (engine::content::cooked_asset_generation_ok(kMesh) ||
             load_mesh(kMesh)) {
    result = 583; // a FIFO is not a cooked output
  }
  // The staleness sidecar naming a device returns without reading it.
  const char metaText[] =
      "{\"schemaVersion\":3,\"source\":\"/dev/zero\","
      "\"sourceContentHash\":\"0000000000000001\"}";
  if ((result == 0) &&
      !write_bytes(kMeta, metaText, sizeof(metaText) - 1U)) {
    result = 584;
  }
  if (result == 0) {
    engine::content::reset_cooked_asset_stale_warnings();
    engine::content::warn_if_cooked_asset_stale(kMesh);
  }
  remove_with_stamp(kMesh);
  static_cast<void>(std::remove(kFifo));
  static_cast<void>(std::remove(kMeta));
  return result;
#endif
}

/// A stamp whose lines end in CR LF certifies exactly what the same stamp
/// with LF does. Git for Windows converts a committed text file to CR LF on
/// checkout by default, so every stamp in a cloned project arrives this
/// way; read as part of the line, the CR became the last byte of each
/// recorded output path and every certified asset was refused as missing.
int check_crlf_stamp_certifies_like_lf() {
  constexpr const char *kMesh = "gen_check_crlf.mesh";
  remove_with_stamp(kMesh);
  if (!write_valid_mesh(kMesh)) {
    return 580;
  }
  std::uint64_t meshHash = 0ULL;
  if (!hash_file(kMesh, &meshHash)) {
    return 581;
  }
  char text[1024] = {};
  std::snprintf(text, sizeof(text),
                "SCHEMA %u\r\nTOOL_VERSION %u\r\nSOURCE_HASH 0000000000000001\r\n"
                "IMPORT_HASH 0000000000000002\r\nPLATFORM TestPlat\r\n"
                "OUTPUT %016llx %s\r\n",
                static_cast<unsigned int>(engine::content::kCookStampSchema),
                static_cast<unsigned int>(engine::content::kCookToolVersion),
                static_cast<unsigned long long>(meshHash), kMesh);
  if (!write_stamp_text(kMesh, text)) {
    return 582;
  }
  engine::content::reset_cooked_asset_stale_warnings();
  if (!engine::content::cooked_asset_generation_ok(kMesh) ||
      !load_mesh(kMesh)) {
    return 583; // an intact generation must load whatever ends its lines
  }

  // The line ending is all that is forgiven: the same stamp over changed
  // bytes still rejects.
  engine::content::reset_cooked_asset_stale_warnings();
  const char junk[] = "not the certified bytes";
  if (!write_bytes(kMesh, junk, sizeof(junk) - 1U)) {
    return 584;
  }
  if (engine::content::cooked_asset_generation_ok(kMesh) || load_mesh(kMesh)) {
    return 585;
  }
  remove_with_stamp(kMesh);
  return 0;
}

/// What the log said while a check ran: every warning, and those that name
/// `path`.
struct Warnings final {
  const char *path = nullptr;
  int all = 0;
  int naming = 0;
};

void count_warning(engine::core::LogLevel level, const char * /*channel*/,
                   const char *message, void *userData) noexcept {
  auto *warnings = static_cast<Warnings *>(userData);
  if (level == engine::core::LogLevel::Warning) {
    ++warnings->all;
    warnings->naming += (std::strstr(message, warnings->path) != nullptr);
  }
}

/// EXPECTATION: only an output of a type an author writes is a document,
/// and in a folder that is hidden none is, though a name of its own that
/// starts with a dot hides nothing.
int check_which_outputs_are_documents() {
  using engine::content::cook_output_is_document;
  for (const char *path :
       {"cart.Red.mat", "cart.prefab", "parts/cart.mat", ".cart.Red.mat"}) {
    if (!cook_output_is_document(path)) {
      std::fprintf(stderr, "%s is a document\n", path);
      return 590;
    }
  }
  for (const char *path :
       {"cart.mesh", "cart.mesh.cookmeta", "cart.skel", "cart.walk.anim",
        ".thumbnails/cart.mesh.png", ".thumbnails/cart.mat",
        "Samples~/cart.mat", "cart", ""}) {
    if (cook_output_is_document(path)) {
      std::fprintf(stderr, "%s is no document\n", path);
      return 591;
    }
  }
  return cook_output_is_document(nullptr) ? 592 : 0;
}

/// EXPECTATION (#1644): whatever the material a cook made holds now, the
/// mesh beside it loads without a word; with the material gone it loads
/// with one warning, which names it; and a changed mesh beside a changed
/// material is refused as ever. On base a material saved in the editor, or
/// deleted, made its mesh refuse to load.
int check_document_never_rejects() {
  constexpr const char *kMesh = "gen_check_document.mesh";
  constexpr const char *kMaterial = "gen_check_document.Red.mat";
  remove_with_stamp(kMesh);
  std::uint64_t meshHash = 0ULL;
  if (!write_valid_mesh(kMesh) || !hash_file(kMesh, &meshHash)) {
    return 593;
  }
  // The recorded hash is of no file here: what a cook wrote before the
  // author changed it.
  char outputs[512] = {};
  std::snprintf(outputs, sizeof(outputs),
                "OUTPUT %016llx %s\nOUTPUT 0000000000000001 %s\n",
                static_cast<unsigned long long>(meshHash), kMesh, kMaterial);
  const char authored[] = "{\"roughness\": 0.25}";
  if (!write_stamp(kMesh, outputs) ||
      !write_bytes(kMaterial, authored, sizeof(authored) - 1U)) {
    return 594;
  }
  Warnings warnings{};
  warnings.path = kMaterial;
  if (!engine::core::initialize_logging() ||
      !engine::core::log_register_sink(&count_warning, &warnings)) {
    return 595;
  }
  int result = 0;
  if (!load_mesh(kMesh) || (warnings.all != 0)) {
    result = 596;
  }
  engine::content::reset_cooked_asset_stale_warnings();
  static_cast<void>(std::remove(kMaterial));
  if ((result == 0) &&
      (!load_mesh(kMesh) || (warnings.all != 1) || (warnings.naming != 1))) {
    result = 597;
  }
  engine::content::reset_cooked_asset_stale_warnings();
  const char junk[] = "not the certified bytes";
  if ((result == 0) &&
      (!write_bytes(kMaterial, authored, sizeof(authored) - 1U) ||
       !write_bytes(kMesh, junk, sizeof(junk) - 1U) ||
       engine::content::cooked_asset_generation_ok(kMesh))) {
    result = 598;
  }
  engine::core::log_unregister_sink(&count_warning, &warnings);
  engine::core::shutdown_logging();
  remove_with_stamp(kMesh);
  static_cast<void>(std::remove(kMaterial));
  return result;
}

/// EXPECTATION (#1637): a set that was renamed whole outside the engine, its
/// stamp listing the names its files had, loads as it did before, whatever has
/// those names now; with one of its files changed, or gone, it is refused as
/// ever. On base the renamed mesh was refused, since no file had its old name,
/// or since one did.
int check_a_set_renamed_whole_loads() {
  constexpr const char *kMesh = "gen_check_after.mesh";
  constexpr const char *kSkeleton = "gen_check_after.skel";
  constexpr const char *kFormer = "gen_check_before.skel";
  remove_with_stamp(kMesh);
  static_cast<void>(std::remove(kFormer));
  const char skeleton[] = "a skeleton";
  const char another[] = "another model's skeleton";
  std::uint64_t meshHash = 0ULL;
  std::uint64_t skeletonHash = 0ULL;
  if (!write_valid_mesh(kMesh) || !hash_file(kMesh, &meshHash) ||
      !write_bytes(kSkeleton, skeleton, sizeof(skeleton) - 1U) ||
      !hash_file(kSkeleton, &skeletonHash)) {
    return 610;
  }
  char outputs[512] = {};
  std::snprintf(outputs, sizeof(outputs),
                "OUTPUT %016llx %s\nOUTPUT %016llx gen_check_before.mesh\n",
                static_cast<unsigned long long>(skeletonHash), kFormer,
                static_cast<unsigned long long>(meshHash));
  if (!write_stamp(kMesh, outputs) || !load_mesh(kMesh)) {
    return 611;
  }
  engine::content::reset_cooked_asset_stale_warnings();
  if (!write_bytes(kFormer, another, sizeof(another) - 1U) ||
      !load_mesh(kMesh)) {
    return 612;
  }
  engine::content::reset_cooked_asset_stale_warnings();
  if (!write_bytes(kSkeleton, another, sizeof(another) - 1U) ||
      load_mesh(kMesh)) {
    return 613;
  }
  engine::content::reset_cooked_asset_stale_warnings();
  if ((std::remove(kSkeleton) != 0) || load_mesh(kMesh)) {
    return 614;
  }
  remove_with_stamp(kMesh);
  static_cast<void>(std::remove(kFormer));
  return 0;
}

/// EXPECTATION (#1637): a set of which the rename left one file under its old
/// name loads as before, until a cook since has that name; a material of the
/// author's own at the name another would have now does not make it refuse. On
/// base the file left behind was missed.
int check_a_set_renamed_in_part_loads() {
  constexpr const char *kMesh = "gen_check_after.mesh";
  constexpr const char *kLeft = "gen_check_before.skel";
  constexpr const char *kOwn = "gen_check_after.Skin.mat";
  constexpr const char *kOwnMeta = "gen_check_after.Skin.mat.meta";
  constexpr const char *kOther = "gen_check_before.mesh";
  remove_with_stamp(kMesh);
  remove_with_stamp(kOther);
  const char skeleton[] = "a skeleton";
  const char own[] = "{}";
  std::uint64_t meshHash = 0ULL;
  std::uint64_t skeletonHash = 0ULL;
  if (!write_valid_mesh(kMesh) || !hash_file(kMesh, &meshHash) ||
      !write_bytes(kLeft, skeleton, sizeof(skeleton) - 1U) ||
      !hash_file(kLeft, &skeletonHash) ||
      !write_bytes(kOwn, own, sizeof(own) - 1U) ||
      !write_bytes(kOwnMeta, own, sizeof(own) - 1U)) {
    return 630;
  }
  char outputs[512] = {};
  std::snprintf(outputs, sizeof(outputs),
                "OUTPUT %016llx %s\nOUTPUT %016llx %s\n"
                "OUTPUT %016llx gen_check_before.Skin.mat\n",
                static_cast<unsigned long long>(skeletonHash), kLeft,
                static_cast<unsigned long long>(meshHash), kOther, 1ULL);
  int result = 0;
  engine::content::reset_cooked_asset_stale_warnings();
  if (!write_stamp(kMesh, outputs) || !load_mesh(kMesh)) {
    result = 631;
  }
  engine::content::reset_cooked_asset_stale_warnings();
  if ((result == 0) && (!write_stamp(kOther, "") || load_mesh(kMesh))) {
    result = 632;
  }
  remove_with_stamp(kMesh);
  remove_with_stamp(kOther);
  for (const char *file : {kLeft, kOwn, kOwnMeta}) {
    static_cast<void>(std::remove(file));
  }
  return result;
}

/// Writes the record a cook left beside `mesh`: that it was `output`, cooked
/// from `source` when that held what hashes to `sourceHash`.
bool write_record(const std::string &mesh, const char *output,
                  const char *source, std::uint64_t sourceHash) {
  char text[512] = {};
  const int length =
      std::snprintf(text, sizeof(text),
                    "{\"schemaVersion\":%u,\"source\":\"%s\",\"output\":\"%s\","
                    "\"sourceContentHash\":\"%016llx\"}",
                    engine::content::kCookedRecordSchema, source, output,
                    static_cast<unsigned long long>(sourceHash));
  return write_bytes((mesh + ".cookmeta").c_str(), text,
                     static_cast<std::size_t>(length));
}

/// How many of `meshes` a load says are stale.
template <std::size_t N> int stale_among(const char *const (&meshes)[N]) {
  Warnings warnings{};
  warnings.path = "stale cooked asset (source changed";
  if (!engine::core::initialize_logging() ||
      !engine::core::log_register_sink(&count_warning, &warnings)) {
    return -1;
  }
  engine::content::reset_cooked_asset_stale_warnings();
  for (const char *mesh : meshes) {
    engine::content::warn_if_cooked_asset_stale(mesh);
  }
  engine::core::log_unregister_sink(&count_warning, &warnings);
  engine::core::shutdown_logging();
  return (warnings.all == warnings.naming) ? warnings.naming : -1;
}

/// EXPECTATION (#1637): the meshes of a set renamed whole outside the engine,
/// whose records name themselves and their source as they were, are told stale
/// when their own source changed since its cook, and not for the model that
/// has its old name now. On base they were held against that one.
int check_a_renamed_set_knows_its_source() {
  constexpr const char *kMeshes[] = {"gen_check_after.mesh",
                                     "gen_check_after.Body.mesh"};
  constexpr const char *kSource = "gen_check_after.gltf";
  constexpr const char *kFormer = "gen_check_before.gltf";
  const char model[] = "a model";
  const char edited[] = "a model, edited";
  const char another[] = "another model";
  std::uint64_t cooked = 0ULL;
  int result = 0;
  if (!write_bytes(kSource, model, sizeof(model) - 1U) ||
      !hash_file(kSource, &cooked) ||
      !write_record(kMeshes[0], "gen_check_before.mesh", kFormer, cooked) ||
      !write_record(kMeshes[1], "gen_check_before.Body.mesh", kFormer,
                    cooked) ||
      !write_bytes(kFormer, another, sizeof(another) - 1U)) {
    result = 620;
  } else if (stale_among(kMeshes) != 0) {
    result = 621;
  } else if (!write_bytes(kSource, edited, sizeof(edited) - 1U) ||
             (stale_among(kMeshes) != 2)) {
    result = 622;
  } else if ((std::remove(kSource) != 0) || (stale_among(kMeshes) != 0)) {
    result = 623; // with its source not there, nothing is said of either
  }
  static_cast<void>(std::remove(kFormer));
  static_cast<void>(std::remove(kSource));
  for (const char *mesh : kMeshes) {
    static_cast<void>(std::remove((std::string(mesh) + ".cookmeta").c_str()));
  }
  return result;
}

} // namespace

/// Runs this executable or test program.
int main() {
  // mesh_loader.cpp compiles standalone into this suite; its GPU upload
  // entry points are never called on the CPU decode path, so no device is
  // live.
  engine::tests::fake_log().present = false;
  engine::tests::fake_log().initializeSucceeds = false;
  engine::content::reset_cooked_asset_stale_warnings();

  int result = check_certified_and_mixed_generation();
  if (result != 0) {
    return result;
  }
  result = check_recook_revalidates_without_reset();
  if (result != 0) {
    return result;
  }
  result = check_missing_essential_output_rejects();
  if (result != 0) {
    return result;
  }
  result = check_malformed_manifest_rejects();
  if (result != 0) {
    return result;
  }
  result = check_thumbnail_drift_stays_loadable();
  if (result != 0) {
    return result;
  }
  result = check_uncertified_assets_stay_loadable();
  if (result != 0) {
    return result;
  }
  engine::content::reset_cooked_asset_stale_warnings();
  result = check_long_manifest_is_read_whole();
  if (result != 0) {
    return result;
  }
  result = check_stamp_without_tool_version_rejects();
  if (result != 0) {
    return result;
  }

  result = check_foreign_contract_rejects();
  if (result != 0) {
    return result;
  }
  engine::content::reset_cooked_asset_stale_warnings();
  result = check_relative_manifest_loads_from_any_cwd();
  if (result != 0) {
    return result;
  }
  engine::content::reset_cooked_asset_stale_warnings();
  result = check_non_regular_files_are_refused_promptly();
  if (result != 0) {
    return result;
  }
  engine::content::reset_cooked_asset_stale_warnings();
  result = check_crlf_stamp_certifies_like_lf();
  if (result != 0) {
    return result;
  }
  result = check_which_outputs_are_documents();
  if (result != 0) {
    return result;
  }
  engine::content::reset_cooked_asset_stale_warnings();
  result = check_a_set_renamed_whole_loads();
  if (result != 0) {
    return result;
  }
  result = check_a_set_renamed_in_part_loads();
  if (result != 0) {
    return result;
  }
  result = check_a_renamed_set_knows_its_source();
  if (result != 0) {
    return result;
  }
  engine::content::reset_cooked_asset_stale_warnings();
  return check_document_never_rejects();
}
