// Settles what an earlier cook left: brings what a rename outside the engine
// left under its old name to the new one, and retires what the last cook no
// longer accounts for, the outputs of the previous manifest, a thumbnail that
// could not be made again, and the same-named strays no manifest lists.

#include "packer_shared.h"

#include "engine/content/asset_type_table.h"
#include "engine/content/cook_contract.h"
#include "engine/content/cook_stamp_names.h"

#include <algorithm>
#include <cstdint>
#include <cstdio>
#include <cstring>
#include <filesystem>
#include <string>
#include <system_error>
#include <vector>

namespace {

/// The folder the stamp of `outputPath` is in, normalized and ending in
/// one `/`.
std::string stamp_folder(const char *outputPath) {
  std::string folder = std::filesystem::path(normalized_os_path(outputPath))
                           .parent_path()
                           .generic_string();
  while (!folder.empty() && (folder.back() == '/')) {
    folder.pop_back();
  }
  return folder + "/";
}

/// The one of `outputs` that is the file `normalized` names, or null.
const std::string *find_output(const std::vector<std::string> &outputs,
                               const std::string &normalized) {
  const auto it = std::find_if(
      outputs.begin(), outputs.end(), [&normalized](const std::string &output) {
        return names_same_file(normalized_os_path(output), normalized);
      });
  return (it != outputs.end()) ? &*it : nullptr;
}

/// Whether nothing is at `path`, and no .meta that would give what is put
/// there the identity of another asset.
bool is_free(const std::string &path) {
  std::error_code ec{};
  const std::filesystem::path file(path);
  const std::filesystem::path sidecar(path + ".meta");
  return !std::filesystem::exists(file, ec) && !ec &&
         !std::filesystem::exists(sidecar, ec) && !ec;
}

/// Renames the file at `from` to `to`; false, with the reason on stderr, when
/// it cannot be.
bool rename_file(const std::string &from, const std::string &to) {
  std::error_code ec{};
  std::filesystem::rename(std::filesystem::path(from),
                          std::filesystem::path(to), ec);
  if (ec) {
    std::fprintf(stderr, "error: failed to rename %s to %s: %s\n", from.c_str(),
                 to.c_str(), ec.message().c_str());
  }
  return !ec;
}

} // namespace

bool respell_output(const std::string &from, const std::string &to) {
  const std::string was = normalized_os_path(from);
  const std::string now = normalized_os_path(to);
  return (was == now) || rename_file(was, now);
}

bool bring_left_behind(const char *outputPath) {
  std::uint64_t sourceHash = 0ULL;
  std::vector<DependencyDigest> dependencies{};
  std::vector<OutputRecord> outputs{};
  if (!read_cook_stamp(outputPath, &sourceHash, &dependencies, nullptr, nullptr,
                       &outputs, nullptr, nullptr)) {
    return true;
  }
  for (const OutputRecord &output : outputs) {
    if (output.renamedPath.empty() || !is_free(output.renamedPath) ||
        !output_is_current(output, true)) {
      continue;
    }
    if (!rename_file(output.path, output.renamedPath)) {
      return false;
    }
    std::printf("renamed %s to %s, as the rest of what was cooked with it\n",
                output.path.c_str(), output.renamedPath.c_str());
  }
  return true;
}

bool remove_stale_output(const std::string &path) {
  const std::filesystem::path file(path);
  std::error_code ec{};
  const std::filesystem::file_type type =
      std::filesystem::status(file, ec).type();
  if ((type != std::filesystem::file_type::not_found) &&
      (type != std::filesystem::file_type::regular)) {
    std::fprintf(stderr,
                 "error: stale cooked output is not a regular file; not "
                 "removed: %s\n",
                 path.c_str());
    return false;
  }
  const bool removed = std::filesystem::remove(file, ec);
  if (ec) {
    std::fprintf(stderr, "error: failed to remove stale cooked output: %s\n",
                 path.c_str());
    return false;
  }
  if (removed) {
    std::printf("removed stale cooked output: %s\n", path.c_str());
  }
  return true;
}

/// Retires previous-manifest outputs the current cook no longer
/// produces, after the new outputs committed and before the new stamp:
/// a failed deletion must block the stamp so it can never certify an
/// output set still containing stale files. Pre-manifest
/// stamps list nothing, so their strays are out of reach here and are
/// retired by the one-time tool-version recook only going forward.
bool remove_stale_outputs(const char *outputPath,
                          const std::vector<std::string> &currentOutputs) {
  std::uint64_t previousSourceHash = 0ULL;
  std::vector<DependencyDigest> previousDependencies{};
  std::vector<OutputRecord> previousOutputs{};
  std::uint32_t previousSchema = 0U;
  if (!read_cook_stamp(outputPath, &previousSourceHash, &previousDependencies,
                       nullptr, nullptr, &previousOutputs, nullptr,
                       &previousSchema)) {
    return true;
  }
  if (previousSchema < 4U) {
    // A legacy manifest's paths were whatever the old invocation named,
    // with no containment; retiring them could delete anything.
    // The tool-version recook re-certifies the set; strays are the
    // orphan sweep's, which only reaches same-base siblings.
    std::printf("legacy cook stamp: stale outputs not retired: %s\n",
                outputPath);
    return true;
  }

  const std::string folder = stamp_folder(outputPath);
  const bool renamed =
      engine::content::read_stamped_names(outputPath).renamed();
  for (const OutputRecord &record : previousOutputs) {
    if (record.document) {
      continue;
    }
    const std::string normalized = normalized_os_path(record.path);
    if (const std::string *current = find_output(currentOutputs, normalized)) {
      if (!respell_output(record.path, *current)) {
        return false;
      }
      continue;
    }
    // The reader already refused an escaping path; this re-checks the
    // joined result so no removal can ever reach outside the stamp's
    // directory.
    if (normalized.compare(0U, folder.size(), folder) != 0) {
      std::fprintf(stderr,
                   "error: stale cooked output outside the stamp "
                   "directory; not removed: %s\n",
                   record.path.c_str());
      return false;
    }
    // The stamp of a renamed set lists none of these names, so it takes the
    // bytes to show that the file is the set's own.
    if (renamed && !output_is_current(record, true)) {
      continue;
    }
    if (!remove_stale_output(record.path)) {
      return false;
    }
  }

  return true;
}

bool retire_stale_thumbnail(const char *thumbPath, const char *checksumPath) {
  bool ok = true;
  const char *paths[2] = {thumbPath, checksumPath};
  for (const char *path : paths) {
    if ((path == nullptr) || (path[0] == '\0')) {
      continue;
    }
    std::error_code removeError{};
    static_cast<void>(
        std::filesystem::remove(std::filesystem::path(path), removeError));
    if (removeError) {
      std::fprintf(
          stderr, "error: failed to retire stale thumbnail output: %s\n", path);
      ok = false;
    }
  }
  return ok;
}

namespace {

/// Filename component of a manifest or disk path (either separator).
std::string manifest_entry_filename(const std::string &path) {
  const std::size_t separator = path.find_last_of("/\\");
  return (separator == std::string::npos) ? path : path.substr(separator + 1U);
}

/// Whether the name ends with the given suffix.
bool name_ends_with(const std::string &name, const char *suffix) {
  const std::size_t suffixLength = std::strlen(suffix);
  return (name.size() >= suffixLength) &&
         (name.compare(name.size() - suffixLength, suffixLength, suffix) == 0);
}

} // namespace

bool sweep_orphan_outputs(const char *outputPath) {
  if (outputPath == nullptr) {
    return false;
  }

  std::uint64_t stampSourceHash = 0ULL;
  std::vector<DependencyDigest> stampDependencies{};
  std::vector<OutputRecord> stampOutputs{};
  if (!read_cook_stamp(outputPath, &stampSourceHash, &stampDependencies,
                       nullptr, nullptr, &stampOutputs, nullptr, nullptr) ||
      stampOutputs.empty()) {
    std::fprintf(stderr,
                 "error: orphan sweep needs a manifest-bearing cook stamp: "
                 "%s.cookstamp\n",
                 outputPath);
    return false;
  }

  const std::filesystem::path cookedPath(outputPath);
  std::filesystem::path directory = cookedPath.parent_path();
  if (directory.empty()) {
    directory = ".";
  }

  std::string baseName = cookedPath.filename().string();
  const std::size_t baseDot = baseName.rfind('.');
  if (baseDot != std::string::npos) {
    baseName.resize(baseDot);
  }
  const std::string basePrefix = baseName + ".";

  const std::string outputFilename = cookedPath.filename().string();
  std::vector<std::string> protectedNames{};
  std::vector<std::string> siblingMeshNames{};
  std::error_code scanError{};
  for (std::filesystem::directory_iterator entry(directory, scanError), end{};
       !scanError && (entry != end); entry.increment(scanError)) {
    const std::string entryName = entry->path().filename().string();
    if (name_ends_with(entryName, engine::content::kCookStampSuffix)) {
      const std::string ownerPath =
          (directory / entryName.substr(0U, entryName.size() - 10U)).string();
      std::uint64_t siblingSourceHash = 0ULL;
      std::vector<DependencyDigest> siblingDependencies{};
      std::vector<OutputRecord> siblingOutputs{};
      if (read_cook_stamp(ownerPath.c_str(), &siblingSourceHash,
                          &siblingDependencies, nullptr, nullptr,
                          &siblingOutputs, nullptr, nullptr)) {
        for (const OutputRecord &record : siblingOutputs) {
          protectedNames.push_back(manifest_entry_filename(record.path));
        }
      }
    }
    if (name_ends_with(entryName, ".mesh") && (entryName != outputFilename)) {
      siblingMeshNames.push_back(entryName);
    }
  }
  if (scanError) {
    std::fprintf(stderr, "error: orphan sweep failed to scan directory: %s\n",
                 directory.string().c_str());
    return false;
  }

  // Everything a mesh cook leaves beside its output: the derived asset
  // types' cooked forms (from the type table) plus the cook's own sidecars.
  std::vector<const char *> sweptSuffixes = {".hull", ".cookmeta"};
  for (std::size_t i = 0U; i < engine::content::kAssetTypeCount; ++i) {
    const engine::content::AssetTypeDescriptor &row =
        engine::content::asset_type_descriptor(
            static_cast<engine::content::AssetTypeTag>(i));
    if (row.policy != engine::content::AssetSourcePolicy::Derived) {
      continue;
    }
    for (std::size_t j = 0U; j < row.cookedSuffixCount; ++j) {
      sweptSuffixes.push_back(row.cookedSuffixes[j]);
    }
  }
  std::vector<std::string> orphanNames{};
  scanError.clear();
  for (std::filesystem::directory_iterator entry(directory, scanError), end{};
       !scanError && (entry != end); entry.increment(scanError)) {
    const std::string entryName = entry->path().filename().string();
    if (entryName.compare(0U, basePrefix.size(), basePrefix) != 0) {
      continue;
    }
    const char *matchedSuffix = nullptr;
    for (const char *suffix : sweptSuffixes) {
      if (name_ends_with(entryName, suffix)) {
        matchedSuffix = suffix;
        break;
      }
    }
    if (matchedSuffix == nullptr) {
      continue;
    }
    if (std::find(protectedNames.begin(), protectedNames.end(), entryName) !=
        protectedNames.end()) {
      continue;
    }
    const std::string stem =
        entryName.substr(0U, entryName.size() - std::strlen(matchedSuffix));
    std::string owningMesh{};
    if ((std::strcmp(matchedSuffix, ".hull") == 0) ||
        (std::strcmp(matchedSuffix, ".cookmeta") == 0)) {
      owningMesh = stem;
    } else if (std::strcmp(matchedSuffix, ".skel") == 0) {
      owningMesh = stem + ".mesh";
    } else {
      const std::size_t clipDot = stem.rfind('.');
      if (clipDot != std::string::npos) {
        owningMesh = stem.substr(0U, clipDot) + ".mesh";
      }
    }
    if (!owningMesh.empty() &&
        (std::find(siblingMeshNames.begin(), siblingMeshNames.end(),
                   owningMesh) != siblingMeshNames.end())) {
      continue;
    }
    orphanNames.push_back(entryName);
  }
  if (scanError) {
    std::fprintf(stderr, "error: orphan sweep failed to scan directory: %s\n",
                 directory.string().c_str());
    return false;
  }

  std::sort(orphanNames.begin(), orphanNames.end());
  for (const std::string &orphanName : orphanNames) {
    const std::filesystem::path orphanPath = directory / orphanName;
    std::error_code removeError{};
    if (!std::filesystem::remove(orphanPath, removeError) || removeError) {
      std::fprintf(stderr, "error: failed to remove orphan cooked output: %s\n",
                   orphanPath.string().c_str());
      return false;
    }
    std::printf("removed orphan cooked output: %s\n",
                orphanPath.string().c_str());
  }

  return true;
}
