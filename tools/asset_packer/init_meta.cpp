// Implements `asset_packer --init-meta <dir>`: identification
// (engine/content/asset_identification.h) of a folder from the command line,
// for a project no editor has open and for content no editor opens. It
// stops on nothing: every file that could not be given an identity, and every
// folder that could not be read, is named on stderr, and the exit code says
// there was one.

#include "packer_shared.h"

#include <cstdio>
#include <cstring>
#include <filesystem>
#include <string>
#include <system_error>

#include "engine/content/asset_identification.h"

namespace {

namespace ct = engine::content;

/// The directory after --init-meta; nullptr, said on stderr, without one.
const char *directory_argument(int argc, char **argv) noexcept {
  for (int i = 1; (i + 1) < argc; ++i) {
    if (std::strcmp(argv[i], "--init-meta") == 0) {
      return argv[i + 1];
    }
  }
  std::fprintf(stderr, "error: --init-meta needs a directory\n");
  return nullptr;
}

} // namespace

int run_init_meta(int argc, char **argv) {
  const char *root = directory_argument(argc, argv);
  if (root == nullptr) {
    return 1;
  }
  std::error_code ec{};
  if (!std::filesystem::is_directory(root, ec) || ec) {
    std::fprintf(stderr, "error: --init-meta: not a directory: %s\n", root);
    return 1;
  }
  const ct::Identification result =
      ct::identify_assets(root, ct::ExistingSidecars::Check);
  for (const std::string &folder : result.unread) {
    std::fprintf(stderr,
                 "error: %s could not be read, so nothing in it was given an "
                 "identity\n",
                 folder.c_str());
  }
  for (const ct::IdentificationFailure &failure : result.failures) {
    std::fprintf(stderr, "error: %s %s\n", failure.osPath.c_str(), failure.why);
  }
  if (result.awaitingCook > 0U) {
    std::printf("--init-meta %s: %zu materials or prefabs are named after a "
                "model whose cook has not finished; cook it, then run this "
                "again\n",
                root, result.awaitingCook);
  }
  if (result.formerCook > 0U) {
    std::printf("--init-meta %s: %zu materials or prefabs are as the cook of "
                "a model made them, but no cook stamp lists them; cook the "
                "model again, or delete them\n",
                root, result.formerCook);
  }
  if (result.beingWritten > 0U) {
    std::printf("--init-meta %s: %zu files or folders are still being "
                "written; run this again once they are done\n",
                root, result.beingWritten);
  }
  std::printf("--init-meta %s: %zu identified, %zu already had one, "
              "%zu not identity-bearing, %zu failed\n",
              root, result.created, result.alreadyIdentified, result.skipped,
              result.failures.size());
  return (result.failures.empty() && result.unread.empty()) ? 0 : 1;
}
