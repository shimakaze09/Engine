// The asset packer's command line: cooks one source through the importer
// that claims its type (importer.h) and certifies the outputs with a cook
// stamp, or runs the shader cook, the identity migration or a move.

#include <cstdint>
#include <cstdio>
#include <cstring>
#include <string>
#include <vector>

#include "engine/content/asset_type_table.h"
#include "engine/content/cook_contract.h"
#include "engine/content/import_settings_resolve.h"
#include "engine/core/atomic_file.h"

#include "asset_move.h"
#include "cooked_documents.h"
#include "generated_manifest.h"
#include "importer.h"
#include "packer_shared.h"
#include "shader_cook.h"

namespace {

void print_usage() {
  std::fprintf(stderr,
               "usage: asset_packer <source> <output> "
               "[--dep <dependency_path>]... "
               "[--force] [--verify] [--sweep-orphans] "
               "[--platform <tag>]\n"
               "       a .surface also takes --shaderc <path> "
               "--shader-include <bgfx src dir> --engine-shaders <dir> "
               "[--profiles <csv>]\n"
               "   or: asset_packer --shader-manifest <shaders.manifest> "
               "--shader-out <dir> --shaderc <path> "
               "--shader-include <dir> [--profiles <csv>] [--force]\n"
               "   or: asset_packer --init-meta <assets-dir>\n"
               "   or: asset_packer --move <from> <to> [--root <dir>] "
               "[the toolchain flags, to rename a .surface]\n");
}

/// Reads the shader toolchain flag at argv[i] into `shaders`: the number
/// of arguments it took (flag and value), 0 when argv[i] is not one, or
/// -1 when its value is missing.
int take_toolchain_argument(int argc, char **argv, int i,
                            engine::tools::ShaderToolchain *shaders) {
  std::string *const targets[] = {&shaders->shaderc, &shaders->bgfxInclude,
                                  &shaders->engineShaders, &shaders->profiles};
  const char *const flags[] = {"--shaderc", "--shader-include",
                               "--engine-shaders", "--profiles"};
  for (std::size_t f = 0U; f < std::size(flags); ++f) {
    if (std::strcmp(argv[i], flags[f]) == 0) {
      if ((i + 1) >= argc) {
        return -1;
      }
      *targets[f] = argv[i + 1];
      return 2;
    }
  }
  return 0;
}

} // namespace

bool ensure_directory_exists(const char *dirPath) {
  if (dirPath == nullptr) {
    return false;
  }
  // Every missing level, durably, through core's one directory-creation
  // path: the old single mkdir failed for `build/new/nested/cooked`.
  return engine::core::create_directories_durably(dirPath);
}

/// Runs this executable or test program.
int main(int argc, char **argv) {
  // The bgfx shader cook mode has its own argument shape;
  // dispatch before the glTF flow's positional parsing.
  for (int i = 1; i < argc; ++i) {
    if (std::strcmp(argv[i], "--shader-manifest") == 0) {
      return run_shader_cook(argc, argv);
    }
    if (std::strcmp(argv[i], "--init-meta") == 0) {
      return run_init_meta(argc, argv);
    }
    if (std::strcmp(argv[i], "--move") == 0) {
      return engine::tools::run_asset_move(argc, argv);
    }
  }
  return run_cook(argc, argv);
}

int run_cook(int argc, char **argv,
             const engine::tools::RecordedDocuments *renamed) {
  if (argc < 3) {
    print_usage();
    return 1;
  }

  const char *inputPath = argv[1];
  const char *outputPath = argv[2];

  bool forceRepack = false;
  bool verifyOutputs = false;
  bool sweepOrphans = false;
  const char *platformTag = kAssetCookPlatformTag;
  std::vector<std::string> dependencyPaths{};
  engine::tools::ShaderToolchain shaders{};
  for (int i = 3; i < argc; ++i) {
    const int toolchainArgs = take_toolchain_argument(argc, argv, i, &shaders);
    if (toolchainArgs < 0) {
      print_usage();
      return 8;
    }
    if (toolchainArgs > 0) {
      i += toolchainArgs - 1;
      continue;
    }
    if (std::strcmp(argv[i], "--dep") == 0) {
      if ((i + 1) >= argc) {
        print_usage();
        return 8;
      }
      dependencyPaths.emplace_back(argv[i + 1]);
      ++i;
      continue;
    }

    if (std::strcmp(argv[i], "--force") == 0) {
      forceRepack = true;
      continue;
    }

    if (std::strcmp(argv[i], "--verify") == 0) {
      verifyOutputs = true;
      continue;
    }

    if (std::strcmp(argv[i], "--sweep-orphans") == 0) {
      sweepOrphans = true;
      continue;
    }

    if (std::strcmp(argv[i], "--platform") == 0) {
      if ((i + 1) >= argc) {
        print_usage();
        return 8;
      }
      platformTag = argv[i + 1];
      ++i;
      continue;
    }

    print_usage();
    return 9;
  }

  if (!is_valid_platform_tag(platformTag)) {
    std::fprintf(stderr,
                 "error: invalid platform tag (single token, <64 chars)\n");
    return 9;
  }

  // The importer is chosen by the type the asset type table gives the
  // source, the same classification the catalog makes.
  const engine::content::AssetClassification input =
      engine::content::classify_asset_path(inputPath);
  const engine::tools::Importer *importer =
      input.source ? engine::tools::find_importer(input.tag) : nullptr;
  if (importer == nullptr) {
    std::fprintf(stderr,
                 "error: no importer cooks %s: it is not the source of a "
                 "cooked asset type\n",
                 inputPath);
    return 2;
  }

  bool sourceHashOk = false;
  const std::uint64_t sourceHash = hash_file_contents(inputPath, &sourceHashOk);
  if (!sourceHashOk) {
    std::fprintf(stderr, "error: failed to read input file for hashing\n");
    return 10;
  }

  std::vector<DependencyDigest> dependencyDigests{};
  if (!build_dependency_digests(dependencyPaths, &dependencyDigests)) {
    return 11;
  }
  if (importer->compilesShaders &&
      (shaders.shaderc.empty() || shaders.bgfxInclude.empty() ||
       shaders.engineShaders.empty())) {
    std::fprintf(stderr,
                 "error: %s compiles shaders: give --shaderc, "
                 "--shader-include and --engine-shaders\n",
                 inputPath);
    return 9;
  }
  if (importer->discover_dependencies != nullptr) {
    importer->discover_dependencies(
        engine::tools::DependencyQuery{
            inputPath, hash_path_to_asset_id(inputPath), &shaders},
        &dependencyDigests);
  }

  // From the source's authored sidecar, or an enclosing folder's. The
  // cooked record is derived and regenerable, so it can never be where an
  // author's settings live.
  engine::content::ResolvedImportSettings settings{};
  if (!engine::content::resolve_import_settings(inputPath, &settings)) {
    // Cooking at the defaults would throw away what the author typed and
    // look like it worked.
    std::fprintf(stderr,
                 "error: the source's import settings are unknown: a "
                 "sidecar could not be read; fix or remove it: %s.meta\n",
                 settings.unreadable);
    return 22;
  }
  // The cook key pairs the settings that change the cooked bytes with the
  // importer's logic revision, so a logic change recooks (and re-renders
  // any thumbnail derived from the cooked data) without a settings edit.
  std::uint64_t settingsHash = importer->hash_settings(settings);
  if (importer->compilesShaders) {
    settingsHash = engine::tools::fold_shader_profiles(settingsHash, shaders);
  }
  const std::uint64_t settingsKey =
      cook_settings_key(settingsHash, importer->logicRevision);

  // Sort dependencies by path for deterministic output.
  sort_dependency_digests(dependencyDigests);

  // A generated source (or dependency) is cooked only when its
  // directory manifest certifies these exact bytes; the generators write
  // that manifest last, so a source that disagrees with it belongs to an
  // interrupted publish and would cook as a mixed generation.
  {
    char refusal[1024] = {};
    if (!generated_source_certified(inputPath, sourceHash, refusal,
                                    sizeof(refusal))) {
      std::fprintf(stderr, "error: %s\n", refusal);
      return 21;
    }
    for (const DependencyDigest &dependency : dependencyDigests) {
      if ((dependency.hash != engine::content::kAbsentDependencyHash) &&
          !generated_source_certified(dependency.path.c_str(), dependency.hash,
                                      refusal, sizeof(refusal))) {
        std::fprintf(stderr, "error: %s\n", refusal);
        return 21;
      }
    }
  }

  // Read before the cook, whose stamp replaces the one that says them. A
  // renamed source's old set is still there, its stamp the one that tells
  // whether the source changed too.
  engine::tools::RecordedDocuments recorded{};
  if (renamed != nullptr) {
    recorded = *renamed;
    recorded.onlyRenamed =
        !should_repack(recorded.renamedFrom.c_str(), sourceHash,
                       dependencyDigests, settingsKey, platformTag);
  } else {
    if (importer->stamped && !bring_left_behind(outputPath)) {
      return 18;
    }
    if (!engine::tools::read_recorded_documents(inputPath, outputPath,
                                                &recorded)) {
      return 10;
    }
  }
  if (!forceRepack && importer->stamped &&
      !engine::tools::documents_need_cook(recorded) &&
      stamp_names_source(outputPath, recorded.source.guid) &&
      !should_repack(outputPath, sourceHash, dependencyDigests, settingsKey,
                     platformTag, verifyOutputs)) {
    std::printf("asset up-to-date; skipped recook: %s\n", outputPath);
    if (sweepOrphans && !sweep_orphan_outputs(outputPath)) {
      return 19;
    }
    return 0;
  }

  const int journalExitCode =
      engine::tools::begin_cook_journal(outputPath, recorded);
  if (journalExitCode != 0) {
    return journalExitCode;
  }
  engine::tools::CookRequest request{};
  request.inputPath = inputPath;
  request.outputPath = outputPath;
  request.settings = &settings;
  request.sourceHash = sourceHash;
  request.dependencies = &dependencyDigests;
  request.settingsKey = settingsKey;
  request.shaders = &shaders;
  request.recorded = &recorded;
  engine::tools::CookResult cooked = importer->cook(request);
  if (cooked.exitCode != 0) {
    engine::tools::settle_failed_cook(outputPath, recorded);
    return cooked.exitCode;
  }
  if (!importer->stamped) {
    return 0;
  }

  const int documentsExitCode =
      engine::tools::write_documents(outputPath, recorded, &cooked.outputs);
  if (documentsExitCode != 0) {
    return documentsExitCode;
  }
  if (!engine::tools::retire_documents(recorded, &cooked.outputs) ||
      !remove_stale_outputs(outputPath, cooked.outputs.paths)) {
    return 18;
  }

  // The stamp is the cook's commit marker: written only after every
  // output above landed (and stale outputs of the previous manifest were
  // retired), so any interruption leaves no fresh stamp but the journal,
  // and the next run recooks the full output set.
  const CookSource source{inputPath, recorded.source.guid};
  if (!write_cook_stamp(outputPath, &source, sourceHash, dependencyDigests,
                        settingsKey, platformTag, cooked.outputs)) {
    std::fprintf(stderr, "error: failed to write cook stamp\n");
    return 13;
  }
  engine::tools::remove_cook_journal(outputPath);

  if (sweepOrphans && !sweep_orphan_outputs(outputPath)) {
    return 19;
  }

  std::printf("%s\n", cooked.summary.c_str());
  return 0;
}
