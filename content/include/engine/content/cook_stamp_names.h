// Declares what the files a cook wrote down are called now, for each reader of
// its stamp and records: the provenance index, the checks before a load, the
// editor and the asset packer.
//
// A cook names all it makes after its primary output, "hero.Red.mat" beside
// "hero.mesh", and so the stamp that lists them, "hero.mesh.cookstamp". Files
// renamed outside the engine take their stamp along, and it still lists the
// names the cook gave them: what the stamp itself is called then says what
// theirs have become. A file among them may have been left out, or its new name
// taken by an asset of the author's own (StampedNames::find). So it is with the
// record beside a cooked mesh, "hero.mesh.cookmeta", which names that mesh and
// its source, "hero.gltf".

#pragma once

#include <filesystem>
#include <string>
#include <string_view>

namespace engine::content {

/// The names the outputs of one cook have now, worked out from its stamp.
class StampedNames final {
public:
  /// `output` is the path of the file the stamp is beside, which is the
  /// stamp's own without kCookStampSuffix; `stampText` is what the stamp holds.
  /// Reads the disk only when the two disagree: whether other letter case
  /// makes two names of it, and whether a cook since has the listed names.
  StampedNames(const std::filesystem::path &output, std::string_view stampText);

  /// Whether the outputs, or copies of them, have other names than the stamp
  /// lists. Not so for a stamp that is named after the output all the others
  /// it lists are named after, nor for one that lists no such output, as a
  /// shader manifest's: that one's names stand.
  bool renamed() const noexcept { return !m_now.empty(); }

  /// What the output listed as `listed` is called now, by its set's names
  /// alone, relative to the stamp's folder as `listed` is. It need not be
  /// there. Empty when the outputs were renamed and `listed` is not named as
  /// they were.
  std::string now(std::string_view listed) const;

  /// Where the output listed as `listed` is, relative to the stamp's folder:
  /// at `now`, except for one of a renamed set that has nothing of the set's
  /// there. It was left out of the rename when its file still has the listed
  /// name, which no cook since has: then it is there. A material or a prefab
  /// with a .meta beside it is an asset of its own, not the set's, in either
  /// place; empty when one has the name and the set's own was not left behind.
  /// Reads the disk for a renamed set alone; allocates.
  std::string find(std::string_view listed) const;

private:
  /// Whether the file listed as `listed` is there under that name still, and
  /// is the set's.
  bool left_behind(std::string_view listed) const;

  /// What the listed names start with, and what the outputs' do now; both
  /// empty unless the two differ.
  std::string m_listed;
  std::string m_now;
  /// The stamp's folder, for a renamed set.
  std::filesystem::path m_folder;
  /// Whether a cook since has the listed names: its stamp or its journal is
  /// beside the output the others were named after.
  bool m_listedTaken = false;
};

/// The names the outputs of the cook that wrote `output` have now, from the
/// stamp beside it. They are as listed when there is no stamp, or none that
/// can be read. Reads the disk; allocates.
StampedNames read_stamped_names(const std::filesystem::path &output);

/// What the record (.cookmeta) beside a cooked output calls that output and
/// the source it was made from: paths relative to the record's folder, by the
/// names the two had at the cook.
struct RecordedNames final {
  std::string_view output{};
  std::string_view source{};
};

/// Where the source `recorded` names is now, relative to the record's folder
/// as it is there, when the output beside the record is `output`. An output
/// named after its source that has another name now was renamed together with
/// it; a source the output was not named after kept its own. Empty when the
/// name `output` has does not tell what the source's has become. Reads
/// nothing of the disk, so the source need not be there; allocates.
std::string source_now(const RecordedNames &recorded,
                       const std::filesystem::path &output);

} // namespace engine::content
