// Declares how the move verb (asset_move.h) finds what a source was cooked to:
// by the stamps in the folder it is cooked to that record its identity, each
// with the files it lists. A stamp is a file like any other to whoever copies
// or renames files outside the engine, so not every one that names the source
// is of a set that is the source's to move.

#pragma once

#include <cstdint>
#include <filesystem>
#include <optional>
#include <string>
#include <vector>

#include "engine/content/asset_identity.h"
#include "engine/content/asset_sidecar.h"
#include "importer.h"
#include "packer_shared.h"

namespace engine::tools {

/// The files a cook stamp names: its outputs and its dependencies, as paths.
struct StampFiles final {
  std::vector<OutputRecord> outputs{};
  std::vector<DependencyDigest> dependencies{};
};

/// Reads the cook stamp at `stampPath`; false when it is not one this packer
/// reads.
bool read_stamp_files(const std::filesystem::path &stampPath, StampFiles *out);

/// Whether a cook wrote the stamp at `stampPath`, which names the files
/// `named`, where it is: beside one of them. A copy some other program made of
/// a stamp alone, "hero.mesh - Copy.cookstamp", is beside none, and lists the
/// files of the one it is a copy of.
bool is_a_cooks_stamp(const std::filesystem::path &stampPath,
                      const StampFiles &named);

/// Whether the name of the file at `path` is `suffix` with something before it.
bool has_suffix(const std::filesystem::path &path, const char *suffix);

/// The cook stamps directly in `directory`; none when it cannot be read.
std::vector<std::filesystem::path>
stamps_in(const std::filesystem::path &directory);

/// Reads the identity `from`'s sidecar gives it, nil unless that reads.
content::SidecarReadResult sidecar_guid(const std::filesystem::path &from,
                                        core::AssetGuid *guid);

/// The importer that cooks `source`, or nullptr when none does. Static.
const Importer *source_importer(const std::filesystem::path &source);

/// The cook stamps that record `guid`, the identity of `source`, in the folder
/// its importer cooks to.
std::vector<std::filesystem::path>
source_stamps(const std::filesystem::path &source, const core::AssetGuid &guid);

/// One cooked set of a source.
struct CookedSet final {
  std::filesystem::path stamp{};
  /// The output the stamp is beside.
  std::string output{};
  StampFiles files{};
  /// Whether the stamp is one alone (is_a_cooks_stamp), so that nothing it
  /// lists is the set's.
  bool loose = false;
  /// What the names of its outputs start with; empty for one that holds none
  /// of the source's assets: a second cook of it under another name
  /// (cooked_outputs_stem), and a loose one.
  std::string stem{};
  /// The local id the stamp gives `output`, none when it gives it none.
  std::optional<std::uint64_t> primary{};
  /// Whether its outputs have other names than their cook gave them
  /// (content::StampedNames).
  bool renamed = false;
};

/// Whether `file`, an output that the stamp of `set` lists, is that set's.
/// After a rename outside the engine another cook's file may have the name, so
/// it takes the bytes the stamp records to show that it is; a document, which
/// its author may have changed, is taken by its name.
bool is_of_set(const CookedSet &set, const OutputRecord &file);

/// Reads the cooked sets of `from`, whose identity is `guid`, beside it or in
/// the folder its importer cooks to. One renamed outside the engine is the
/// source's like any other, unless a set as its cook left it holds the same
/// assets: then it is a copy, and left out. So is the set of another source
/// beside `from` that has the same identity, as `from` has when it was copied
/// with its .meta. False, with why in `refusal`, when a stamp cannot be read.
bool read_cooked_sets(const std::filesystem::path &from,
                      const core::AssetGuid &guid, std::vector<CookedSet> *sets,
                      std::string *refusal);

} // namespace engine::tools
