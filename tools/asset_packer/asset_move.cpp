// Implements `asset_packer --move` (asset_move.h): plans the files a move
// carries, refuses one that would part a source from a dependency it
// names relatively, then copies every file, a cook stamp recording the
// dependencies that stay from its new folder, recooks a renamed source
// under its new name, and removes the origin only once the destination
// is whole.

#include "asset_move.h"

#include <algorithm>
#include <cstdint>
#include <cstdio>
#include <cstring>
#include <filesystem>
#include <map>
#include <optional>
#include <string>
#include <system_error>
#include <utility>
#include <vector>

#include "cooked_documents.h"
#include "engine/content/asset_identity.h"
#include "engine/content/asset_provenance.h"
#include "engine/content/asset_sidecar.h"
#include "engine/content/asset_type_table.h"
#include "engine/content/content_walk.h"
#include "engine/content/cook_contract.h"
#include "engine/content/cook_stamp_names.h"
#include "engine/core/atomic_file.h"
#include "engine/core/file_read.h"
#include "engine/core/nothrow_buffer.h"
#include "importer.h"
#include "packer_shared.h"

namespace engine::tools {
namespace {

namespace fs = std::filesystem;

/// The folder the Assets panel's thumbnails are in, beside what they show.
constexpr const char *kThumbnailFolder = ".thumbnails";

/// One absolute, normalized, `/`-separated spelling, so two names for one
/// file compare equal.
std::string normal(const fs::path &path) {
  std::error_code ec{};
  const fs::path absolute = fs::absolute(path, ec);
  return (ec ? path : absolute).lexically_normal().generic_string();
}

/// One cook a rename makes again: the renamed source cooked to its
/// primary output's renamed path.
struct RenamedCook final {
  fs::path output{};
  /// What the cook is expected to write, each old output's path under the
  /// new name, its stamp and its journal: none is any asset's before
  /// (check_destinations). The documents are apart, since one of them might
  /// be an author's by the time the cook is undone.
  std::vector<fs::path> expected{};
  std::vector<fs::path> expectedDocuments{};
  /// What the old cooked set records of the documents its author changed,
  /// each by the path it is carried to, and of those an asset of its own
  /// had the place of, by the path they have now, so the cook knows them.
  RecordedDocuments documents{};
};

/// Every file a move carries, origin to destination, and the directories
/// it creates and empties.
struct MovePlan final {
  std::vector<std::pair<fs::path, fs::path>> files{};
  /// Each normalized origin's destination, to find whether a file is
  /// carried and where to.
  std::map<std::string, fs::path> carried{};
  /// The importer that wrote each carried cook stamp, by normalized path,
  /// where the source it carries says so.
  std::map<std::string, const Importer *> stampImporters{};
  /// Origin directories of a folder move, parents first.
  std::vector<fs::path> originDirectories{};
  /// A rename's cooks under the new name, and the old cooked sets it
  /// removes once they succeed, a document only while nobody has changed
  /// it.
  std::vector<RenamedCook> recooks{};
  std::vector<fs::path> retired{};
  std::vector<RecordedDocument> retiredDocuments{};
  /// The diagnostic of a refusal.
  std::string refusal{};
};

/// Adds `from` to the plan when it is a file not yet in it.
void plan_file(MovePlan *plan, const fs::path &from, const fs::path &to) {
  std::error_code ec{};
  if (!fs::is_regular_file(from, ec) ||
      !plan->carried.emplace(normal(from), fs::path(normal(to))).second) {
    return;
  }
  plan->files.emplace_back(from, fs::path(normal(to)));
}

/// The files a cook stamp names: its outputs and its dependencies, as
/// paths; false when the stamp is not one this packer reads.
struct StampFiles final {
  std::vector<OutputRecord> outputs{};
  std::vector<DependencyDigest> dependencies{};
};

bool read_stamp_files(const fs::path &stampPath, StampFiles *out) {
  std::string outputPath = stampPath.string();
  outputPath.resize(outputPath.size() - std::strlen(content::kCookStampSuffix));
  std::uint64_t sourceHash = 0ULL;
  return read_cook_stamp(outputPath.c_str(), &sourceHash, &out->dependencies,
                         nullptr, nullptr, &out->outputs, nullptr, nullptr);
}

bool has_suffix(const fs::path &path, const char *suffix) {
  const std::string name = path.filename().string();
  const std::size_t length = std::strlen(suffix);
  return (name.size() > length) &&
         (name.compare(name.size() - length, length, suffix) == 0);
}

/// The cook stamps directly in `directory`.
std::vector<fs::path> stamps_in(const fs::path &directory) {
  std::vector<fs::path> stamps{};
  std::error_code ec{};
  for (fs::directory_iterator it(directory, ec), end; !ec && (it != end);
       it.increment(ec)) {
    if (has_suffix(it->path(), content::kCookStampSuffix)) {
      stamps.push_back(it->path());
    }
  }
  return stamps;
}

/// Adds the browser's thumbnail of `name` in `fromDir` and its checksum,
/// as the thumbnail of `toName` in `toDir`.
void plan_thumbnails(MovePlan *plan, const fs::path &fromDir,
                     const fs::path &toDir, const std::string &name,
                     const std::string &toName) {
  const fs::path thumbs(kThumbnailFolder);
  for (const char *suffix : {".png", ".checksum"}) {
    plan_file(plan, fromDir / thumbs / (name + suffix),
              toDir / thumbs / (toName + suffix));
  }
}

/// True when `file` is a sidecar, a cook's stamp or journal, or an output a
/// stamp beside it lists: each moves only with its source.
bool is_carried_by_a_source(const fs::path &file) {
  if (content::is_asset_sidecar_path(file.string().c_str()) ||
      has_suffix(file, content::kCookStampSuffix) ||
      has_suffix(file, content::kCookJournalSuffix)) {
    return true;
  }
  const std::string target = normal(file);
  for (const fs::path &stamp : stamps_in(file.parent_path())) {
    StampFiles named{};
    if (!read_stamp_files(stamp, &named)) {
      continue;
    }
    for (const OutputRecord &output : named.outputs) {
      if (normal(output.path) == target) {
        return true;
      }
    }
  }
  return false;
}

/// Adds the files a stamp's cook read under the source's folder that are
/// no asset of their own (no sidecar): a glTF's buffer is part of its
/// source, as the editor's Assets panel shows it, so it moves with it and
/// keeps its place beside it. A file with a sidecar (a texture the model
/// reads) is an asset in its own right and stays; a move that leaves it
/// behind is refused by check_dependencies.
void plan_read_parts(MovePlan *plan, const StampFiles &named,
                     const fs::path &fromDir, const fs::path &toDir) {
  for (const DependencyDigest &dependency : named.dependencies) {
    const fs::path relative = fs::path(normal(dependency.path))
                                  .lexically_relative(normal(fromDir));
    std::error_code ec{};
    if (relative.empty() || (*relative.begin() == "..") ||
        fs::exists(fs::path(dependency.path + ".meta"), ec)) {
      continue;
    }
    plan_file(plan, dependency.path, toDir / relative);
  }
}

/// Reads the identity `from`'s sidecar gives it, nil unless that reads.
content::SidecarReadResult sidecar_guid(const fs::path &from,
                                        core::AssetGuid *guid) {
  content::AssetSidecar sidecar{};
  const content::SidecarReadResult read =
      content::read_asset_sidecar(from.string().c_str(), &sidecar);
  *guid = (read == content::SidecarReadResult::Ok) ? sidecar.guid
                                                   : content::kNilAssetGuid;
  return read;
}

/// The importer that cooks `source`, or nullptr when none does.
const Importer *source_importer(const fs::path &source) {
  const content::AssetClassification type =
      content::classify_asset_path(source.string().c_str());
  return type.source ? find_importer(type.tag) : nullptr;
}

/// The cook stamps `source`'s GUID produced, in the folder its importer
/// cooks to.
std::vector<fs::path> source_stamps(const fs::path &source,
                                    const core::AssetGuid &guid) {
  const Importer *importer = source_importer(source);
  fs::path folder = source.parent_path();
  if (importer != nullptr) {
    folder = (folder / importer->cookedFolder).lexically_normal();
  }
  std::vector<fs::path> stamps{};
  for (const fs::path &stamp : stamps_in(folder)) {
    if (content::cook_stamp_source(stamp.string().c_str()) == guid) {
      stamps.push_back(stamp);
    }
  }
  return stamps;
}

/// Reads the identity `from`'s sidecar gives it, nil when it has none: a
/// file without one (a glTF's buffer) has no cooked set either. Refused when
/// the sidecar cannot be read, since its cooked set cannot be told apart.
bool read_source_guid(MovePlan *plan, const fs::path &from,
                      core::AssetGuid *guid) {
  const content::SidecarReadResult read = sidecar_guid(from, guid);
  if ((read == content::SidecarReadResult::Ok) ||
      (read == content::SidecarReadResult::Absent)) {
    return true;
  }
  plan->refusal = from.generic_string() + ".meta cannot be read";
  return false;
}

/// Reads the stamp a cook of `from` wrote, refusing one this packer does
/// not read.
bool read_source_stamp(MovePlan *plan, const fs::path &stamp,
                       const fs::path &from, StampFiles *named) {
  if (read_stamp_files(stamp, named)) {
    return true;
  }
  plan->refusal = stamp.generic_string() +
                  " was written by another packer; reimport " +
                  from.generic_string() + " before moving it";
  return false;
}

/// The output whose cook stamp is at `stamp`.
std::string stamped_output(const fs::path &stamp) {
  std::string output = stamp.string();
  output.resize(output.size() - std::strlen(content::kCookStampSuffix));
  return output;
}

/// Reads what the cooks of `from` to `output` record of its documents,
/// refusing a record that cannot be read.
bool read_source_documents(MovePlan *plan, const fs::path &from,
                           const std::string &output,
                           RecordedDocuments *recorded) {
  if (read_recorded_documents(from.string().c_str(), output.c_str(),
                              recorded)) {
    return true;
  }
  plan->refusal = "what was cooked from it cannot be told from what was "
                  "changed after";
  return false;
}

/// One cooked set of a source.
struct CookedSet final {
  fs::path stamp{};
  /// The output the stamp is beside.
  std::string output{};
  StampFiles files{};
  /// What the names of its outputs start with; empty for one that holds none
  /// of the source's assets: a second cook of it under another name
  /// (cooked_outputs_stem), and a stamp alone, copied by some other program.
  std::string stem{};
  /// Whether its outputs have other names than their cook gave them
  /// (content::StampedNames).
  bool renamed = false;
};

/// Whether a cook made what the stamp of `output`, which names the files
/// `named`, is beside: that is one of those files.
bool is_a_cooks_stamp(const std::string &output, const StampFiles &named) {
  const std::string beside = normal(output);
  return std::any_of(named.outputs.begin(), named.outputs.end(),
                     [&beside](const OutputRecord &listed) {
                       return normal(listed.path) == beside;
                     });
}

/// Reads the cooked sets of `from`, whose identity is `guid`, beside it or in
/// the folder its importer cooks to. One renamed outside the engine is the
/// source's like any other, unless the source has its assets under the names
/// a cook gave them too: then it is a copy, and left out.
bool read_cooked_sets(MovePlan *plan, const fs::path &from,
                      const core::AssetGuid &guid,
                      std::vector<CookedSet> *sets) {
  const std::string sourcePath = from.string();
  const CookSource source{sourcePath.c_str(), guid};
  bool asCooked = false;
  for (const fs::path &stamp : source_stamps(from, guid)) {
    CookedSet set{};
    set.stamp = stamp;
    set.output = stamped_output(stamp);
    if (!read_source_stamp(plan, stamp, from, &set.files)) {
      return false;
    }
    if (is_a_cooks_stamp(set.output, set.files)) {
      set.stem = cooked_outputs_stem(source, set.output.c_str());
    }
    set.renamed = content::read_stamped_names(set.output).renamed();
    asCooked = asCooked || (!set.renamed && !set.stem.empty());
    sets->push_back(std::move(set));
  }
  if (asCooked) {
    std::erase_if(*sets, [](const CookedSet &set) { return set.renamed; });
  }
  return true;
}

/// Adds the cooked sets of `from`, each its stamp with every output that
/// lists, the journal of a cook that did not finish with the documents it
/// names, and the parts its cook read.
bool plan_cooked_sets(MovePlan *plan, const fs::path &from,
                      const fs::path &toDir) {
  core::AssetGuid guid{};
  if (!read_source_guid(plan, from, &guid) ||
      !content::asset_guid_is_valid(guid)) {
    return plan->refusal.empty();
  }
  std::vector<CookedSet> sets{};
  if (!read_cooked_sets(plan, from, guid, &sets)) {
    return false;
  }
  const fs::path fromDir = from.parent_path();
  for (const CookedSet &set : sets) {
    RecordedDocuments recorded{};
    if (!read_source_documents(plan, from, set.output, &recorded)) {
      return false;
    }
    for (const OutputRecord &output : set.files.outputs) {
      const fs::path relative =
          fs::path(output.path).lexically_relative(fromDir);
      plan_file(plan, output.path, toDir / relative);
    }
    for (const RecordedDocument &document : recorded.documents) {
      const fs::path relative =
          fs::path(document.path).lexically_relative(normal(fromDir));
      plan_file(plan, document.path, toDir / relative);
    }
    plan_read_parts(plan, set.files, fromDir, toDir);
    const fs::path journal(cook_journal_path(set.output));
    plan_file(plan, journal, toDir / journal.lexically_relative(fromDir));
    plan_file(plan, set.stamp, toDir / set.stamp.lexically_relative(fromDir));
    plan->stampImporters[normal(set.stamp)] = source_importer(from);
  }
  return true;
}

/// `path` with its name's leading `fromStem` replaced by `toStem`: how a
/// cooked output is named after a renamed source. Empty when the name is
/// not the stem and a suffix, so the output is not named after it.
fs::path renamed_output(const fs::path &path, const std::string &fromStem,
                        const std::string &toStem) {
  const std::string name = path.filename().string();
  const std::string subName(content::cooked_sub_name(fromStem, name));
  return subName.empty() ? fs::path{}
                         : path.parent_path() / (toStem + "." + subName);
}

/// The cooked sets a source has once it is renamed: the path of each one's
/// primary output then, and the one it has now.
using RenamedSets = std::map<std::string, std::string>;

/// Adds the set whose primary output is at `output`, and at `renamed` once the
/// source is renamed. Refused when another has that path then: a source
/// renamed outside the engine and cooked to its new name by hand has two.
bool add_only_set(MovePlan *plan, RenamedSets *sets, const std::string &output,
                  const fs::path &renamed) {
  const std::string current = fs::path(output).generic_string();
  const auto [other, added] = sets->emplace(normal(renamed), current);
  if (!added) {
    plan->refusal = other->second + " and " + current +
                    " are both cooked from it; delete the one you do not use "
                    "before renaming it";
  }
  return added;
}

/// Plans the cook of one cooked set of a renamed source under the new name,
/// and the old outputs, stamp and journal retired once that succeeds. A
/// document its author changed is no cook's to make again, so it is carried to
/// its new name with what the old set records of it, by which the cook knows
/// it and keeps it.
bool plan_renamed_cook(MovePlan *plan, const CookedSet &set,
                       const fs::path &from, const fs::path &to) {
  const std::string &fromStem = set.stem;
  const std::string toStem = to.stem().string();
  RecordedDocuments recorded{};
  if (!read_source_documents(plan, from, set.output, &recorded)) {
    return false;
  }
  RenamedCook cook{};
  cook.output = renamed_output(fs::path(set.output), fromStem, toStem);
  cook.expected.emplace_back(cook.output.string() + content::kCookStampSuffix);
  cook.expected.emplace_back(cook_journal_path(cook.output.string()));
  cook.documents.source = {recorded.source.guid, cook.output.stem().string()};
  cook.documents.renamedFrom = set.output;
  bool named_after = !cook.output.empty();
  for (const OutputRecord &file : set.files.outputs) {
    const fs::path renamed = renamed_output(file.path, fromStem, toStem);
    named_after = named_after && !renamed.empty();
    if (!file.document) {
      cook.expected.push_back(renamed);
      plan->retired.emplace_back(file.path);
    }
  }
  for (RecordedDocument &document : recorded.documents) {
    const fs::path renamed = renamed_output(document.path, fromStem, toStem);
    named_after = named_after && !renamed.empty();
    if (document_was_changed(document)) {
      plan_file(plan, document.path, renamed);
      document.path = normal(renamed);
      cook.documents.documents.push_back(document);
    } else {
      cook.expectedDocuments.push_back(renamed);
      plan->retiredDocuments.push_back(document);
    }
  }
  for (const BlockedDocument &document : recorded.blocked) {
    const fs::path renamed = renamed_output(document.path, fromStem, toStem);
    named_after = named_after && !renamed.empty();
    cook.documents.blocked.push_back(
        BlockedDocument{normal(renamed), document.guid});
  }
  if (!named_after) {
    plan->refusal = set.stamp.generic_string() +
                    " lists an output not named after " + fromStem +
                    "; reimport " + from.filename().generic_string() +
                    " before renaming it";
    return false;
  }
  plan->retired.push_back(set.stamp);
  plan->retired.emplace_back(cook_journal_path(set.output));
  plan->recooks.push_back(std::move(cook));
  return true;
}

/// Plans the cooks a rename makes: one per cooked set of `from`, but for two
/// that stay as they are: a set that has the new name already, which a source
/// renamed outside the engine left it and gets back, and one that holds none
/// of the source's assets, which nothing references.
bool plan_renamed_cooks(MovePlan *plan, const fs::path &from,
                        const fs::path &to) {
  core::AssetGuid guid{};
  if (!read_source_guid(plan, from, &guid) ||
      !content::asset_guid_is_valid(guid)) {
    return plan->refusal.empty();
  }
  std::vector<CookedSet> sets{};
  if (!read_cooked_sets(plan, from, guid, &sets)) {
    return false;
  }
  const std::string toStem = to.stem().string();
  RenamedSets names{};
  for (const CookedSet &set : sets) {
    if (set.stem.empty()) {
      continue;
    }
    if (!add_only_set(plan, &names, set.output,
                      renamed_output(set.output, set.stem, toStem)) ||
        ((set.stem != toStem) && !plan_renamed_cook(plan, set, from, to))) {
      return false;
    }
  }
  return true;
}

/// Plans a file move or rename: the source, its sidecar and its
/// thumbnails, then for a move its cooked sets and the parts its cook
/// read, and for a rename the cooks that remake its outputs under the new
/// name. A rename keeps the folder, so the parts stay beside it.
bool plan_source_move(MovePlan *plan, const fs::path &from,
                      const fs::path &to) {
  const bool rename = from.filename() != to.filename();
  if (rename && (from.parent_path() != to.parent_path())) {
    plan->refusal = "a move keeps the file's name and a rename keeps its "
                    "folder, since a rename is a recook: do one, then the "
                    "other";
    return false;
  }
  if (rename && (from.extension() != to.extension())) {
    plan->refusal = "a rename keeps the extension, which says what the "
                    "file is";
    return false;
  }
  if (is_carried_by_a_source(from)) {
    plan->refusal =
        from.generic_string() + " belongs to a source and moves with it";
    return false;
  }
  const fs::path toDir = to.parent_path();
  plan_file(plan, from, to);
  plan_file(plan, fs::path(from.generic_string() + ".meta"),
            fs::path(to.generic_string() + ".meta"));
  plan_thumbnails(plan, from.parent_path(), toDir, from.filename().string(),
                  to.filename().string());
  return rename ? plan_renamed_cooks(plan, from, to)
                : plan_cooked_sets(plan, from, toDir);
}

/// Records the importer that wrote each cook stamp of each source a
/// folder move carries.
void note_stamp_importers(MovePlan *plan) {
  for (const auto &[from, to] : plan->files) {
    const Importer *importer = source_importer(from);
    core::AssetGuid guid{};
    if ((importer == nullptr) ||
        (sidecar_guid(from, &guid) != content::SidecarReadResult::Ok)) {
      continue;
    }
    for (const fs::path &stamp : source_stamps(from, guid)) {
      plan->stampImporters[normal(stamp)] = importer;
    }
  }
}

/// Plans a folder move: every file under it and its own sidecar.
bool plan_folder_move(MovePlan *plan, const fs::path &from,
                      const fs::path &to) {
  if (normal(to).rfind(normal(from) + "/", 0U) == 0U) {
    plan->refusal = "a folder cannot move into itself";
    return false;
  }
  plan->originDirectories.push_back(from);
  std::error_code ec{};
  for (fs::recursive_directory_iterator it(from, ec), end; !ec && (it != end);
       it.increment(ec)) {
    const fs::path relative = it->path().lexically_relative(from);
    if (it->is_directory(ec)) {
      plan->originDirectories.push_back(it->path());
    } else if (it->is_regular_file(ec)) {
      plan_file(plan, it->path(), to / relative);
    } else {
      plan->refusal = it->path().generic_string() + " is not a regular file";
      return false;
    }
  }
  if (ec) {
    plan->refusal =
        "could not list " + from.generic_string() + ": " + ec.message();
    return false;
  }
  plan_file(plan, fs::path(from.generic_string() + ".meta"),
            fs::path(to.generic_string() + ".meta"));
  note_stamp_importers(plan);
  return true;
}

/// True when the stamp records `dependency` relatively: anything on the
/// stamp's own volume, which the move would leave naming the wrong file.
bool named_relatively(const fs::path &stamp, const std::string &dependency) {
  std::error_code ec{};
  return fs::absolute(stamp, ec).root_name() ==
         fs::absolute(fs::path(dependency), ec).root_name();
}

/// True when the source of the stamp at `stamp` names its dependencies
/// itself, so must keep finding them where it did; false when its
/// importer finds them, so the moved stamp records them again. A stamp
/// whose importer the move does not know is taken to name them.
bool source_names_dependencies(const MovePlan &plan, const fs::path &stamp) {
  const auto it = plan.stampImporters.find(normal(stamp));
  return (it == plan.stampImporters.end()) || (it->second == nullptr) ||
         it->second->sourceNamesDependencies;
}

/// Refuses the plan when a stamp under `root` and a dependency it names
/// relatively end up on different sides of the move, unless the stamp
/// moves and its importer finds that dependency itself: the stamp is then
/// recorded again from its new folder (copy_file_atomically). A stamp
/// left behind by a dependency that moves is always refused, since
/// nothing rewrites it.
bool check_dependencies(MovePlan *plan, const fs::path &root) {
  std::vector<fs::path> stamps{};
  static_cast<void>(
      content::walk_content(root, [&stamps](const content::WalkedPath &path) {
        if (!path.folder &&
            has_suffix(path.entry.path(), content::kCookStampSuffix)) {
          stamps.push_back(path.entry.path());
        }
        return true;
      }));
  for (const fs::path &stamp : stamps) {
    StampFiles named{};
    if (!read_stamp_files(stamp, &named)) {
      continue;
    }
    const bool stampMoves = plan->carried.count(normal(stamp)) != 0U;
    for (const DependencyDigest &dependency : named.dependencies) {
      const bool dependencyMoves =
          plan->carried.count(normal(dependency.path)) != 0U;
      if ((stampMoves != dependencyMoves) &&
          named_relatively(stamp, dependency.path) &&
          (dependencyMoves || source_names_dependencies(*plan, stamp))) {
        plan->refusal = stamp.generic_string() + " names " +
                        fs::path(dependency.path).generic_string() +
                        " relative to itself, and only one of them would "
                        "move; move them together";
        return false;
      }
    }
  }
  return true;
}

/// Whether `file` is one of the Assets panel's thumbnails.
bool is_thumbnail(const fs::path &file) {
  return file.parent_path().filename() == kThumbnailFolder;
}

/// Refuses a destination that exists, or whose folder does not. A thumbnail
/// there refuses nothing: the asset it shows would be a destination too, so it
/// is of one that is gone, and is written over.
bool check_destinations(MovePlan *plan, const fs::path &to) {
  std::error_code ec{};
  if (fs::exists(to, ec) ||
      fs::exists(fs::path(to.generic_string() + ".meta"), ec)) {
    plan->refusal = to.generic_string() + " already exists";
    return false;
  }
  if (!fs::is_directory(to.parent_path(), ec)) {
    plan->refusal = to.parent_path().generic_string() + " is not a folder";
    return false;
  }
  std::vector<fs::path> written{};
  written.reserve(plan->files.size());
  for (const auto &[from, destination] : plan->files) {
    written.push_back(destination);
  }
  for (const RenamedCook &cook : plan->recooks) {
    written.insert(written.end(), cook.expected.begin(), cook.expected.end());
    written.insert(written.end(), cook.expectedDocuments.begin(),
                   cook.expectedDocuments.end());
  }
  for (const fs::path &destination : written) {
    if (!is_thumbnail(destination) && fs::exists(destination, ec)) {
      plan->refusal = destination.generic_string() + " already exists";
      return false;
    }
  }
  return true;
}

bool build_plan(MovePlan *plan, const fs::path &from, const fs::path &to,
                const fs::path &root) {
  std::error_code ec{};
  bool planned = false;
  if (fs::is_directory(from, ec)) {
    planned = plan_folder_move(plan, from, to);
  } else if (fs::is_regular_file(from, ec)) {
    planned = plan_source_move(plan, from, to);
  } else {
    plan->refusal = from.generic_string() + " is not a file or a folder";
  }
  return planned && check_destinations(plan, to) &&
         check_dependencies(plan, root);
}

/// The bytes the move writes at `to` for `from`: its own, except that a
/// cook stamp this packer reads records its dependencies again from its
/// new folder, each at the path the move gives it, so a stamp that moves
/// away from the engine shaders it was cooked against still names them.
/// Every other line, the outputs and every hash, is kept.
bool moved_bytes(const MovePlan &plan, const fs::path &from, const fs::path &to,
                 std::string *bytes) {
  StampFiles named{};
  if (!has_suffix(from, content::kCookStampSuffix) ||
      !read_stamp_files(from, &named)) {
    core::NothrowBuffer<char> whole{};
    std::size_t size = 0U;
    if (core::read_whole_file(from.string().c_str(), &whole, &size) !=
        core::FileReadResult::Ok) {
      return false;
    }
    bytes->assign(whole.data(), size);
    return true;
  }
  const std::size_t suffix = std::strlen(content::kCookStampSuffix);
  std::string output = from.string();
  std::string toOutput = to.string();
  output.resize(output.size() - suffix);
  toOutput.resize(toOutput.size() - suffix);
  return relocate_cook_stamp(
      output.c_str(), toOutput.c_str(),
      [&plan](const std::string &dependency) {
        const auto it = plan.carried.find(normal(dependency));
        return (it != plan.carried.end()) ? it->second.string() : dependency;
      },
      bytes);
}

/// When the file was last written; none when that cannot be told.
std::optional<fs::file_time_type> write_time(const fs::path &file) {
  std::error_code ec{};
  const fs::file_time_type time = fs::last_write_time(file, ec);
  return ec ? std::nullopt : std::optional<fs::file_time_type>(time);
}

/// One file the copy phase wrote, and when its origin had last been
/// written before it was read.
struct CopiedFile final {
  fs::path from{};
  fs::path to{};
  std::optional<fs::file_time_type> modified{};
};

bool copy_file_atomically(const MovePlan &plan, const CopiedFile &file) {
  std::string bytes{};
  core::AtomicFileWriter writer{};
  if (!moved_bytes(plan, file.from, file.to, &bytes) ||
      !writer.begin(file.to.generic_string().c_str()) ||
      !writer.write(bytes.data(), bytes.size()) || !writer.commit()) {
    return false;
  }
  // The copy keeps the file's modification time, as mv does, so a running
  // editor's hot-reload polls, which watch it, see nothing to reload. A
  // time that cannot be kept costs one reload of the same bytes.
  if (file.modified.has_value()) {
    std::error_code ec{};
    fs::last_write_time(file.to, *file.modified, ec);
  }
  return true;
}

/// What the copy phase created: for a rollback, and to tell an origin that
/// was written since from the one that was copied.
struct Written final {
  std::vector<CopiedFile> files{};
  std::vector<fs::path> directories{};
};

void roll_back(const Written &written) {
  std::error_code ec{};
  for (auto it = written.files.rbegin(); it != written.files.rend(); ++it) {
    fs::remove(it->to, ec);
  }
  for (auto it = written.directories.rbegin(); it != written.directories.rend();
       ++it) {
    fs::remove(*it, ec);
  }
}

/// Creates the missing directories above `file`, recording them.
bool make_parents(const fs::path &file, Written *written) {
  std::vector<fs::path> missing{};
  std::error_code ec{};
  for (fs::path dir = file.parent_path(); !dir.empty() && !fs::exists(dir, ec);
       dir = dir.parent_path()) {
    missing.push_back(dir);
  }
  for (auto it = missing.rbegin(); it != missing.rend(); ++it) {
    if (!core::create_directories_durably(it->generic_string().c_str()) ||
        !fs::is_directory(*it, ec)) {
      return false;
    }
    written->directories.push_back(*it);
  }
  return true;
}

/// Copies every planned file, recording it in `written`; on a failure
/// removes what it wrote.
bool copy_all(const MovePlan &plan, Written *written) {
  for (const auto &[from, to] : plan.files) {
    const CopiedFile file{from, to, write_time(from)};
    if (!make_parents(to, written) || !copy_file_atomically(plan, file)) {
      std::fprintf(stderr, "error: could not copy %s to %s; nothing moved\n",
                   from.string().c_str(), to.string().c_str());
      roll_back(*written);
      return false;
    }
    written->files.push_back(file);
  }
  return true;
}

/// Removes what the cooks of the renamed source `source` wrote: every
/// document their records name that is still as a cook wrote it, and every
/// other file they were expected to write, none of which was any asset's
/// before (check_destinations).
void remove_recooked(const MovePlan &plan, const std::string &source) {
  std::error_code ec{};
  for (const RenamedCook &cook : plan.recooks) {
    RecordedDocuments recorded{};
    static_cast<void>(read_recorded_documents(
        source.c_str(), cook.output.string().c_str(), &recorded));
    for (const RecordedDocument &document : recorded.documents) {
      if (!document_was_changed(document)) {
        fs::remove(document.path, ec);
      }
    }
    for (const fs::path &file : cook.expected) {
      fs::remove(file, ec);
    }
  }
}

/// Cooks the renamed source `to` once per cooked set it had, through the
/// same cook the command line runs, with the toolchain flags the move was
/// given (a surface's); on a failure removes what the cooks wrote.
bool recook_renamed(const MovePlan &plan, const fs::path &to, char *program,
                    const std::vector<char *> &cookFlags) {
  std::string source = to.string();
  for (const RenamedCook &cook : plan.recooks) {
    std::string output = cook.output.string();
    std::vector<char *> args{program, source.data(), output.data()};
    args.insert(args.end(), cookFlags.begin(), cookFlags.end());
    args.push_back(nullptr);
    if (run_cook(static_cast<int>(args.size() - 1U), args.data(),
                 &cook.documents) == 0) {
      continue;
    }
    std::fprintf(stderr,
                 "error: %s did not cook under its new name; "
                 "nothing was renamed\n",
                 source.c_str());
    remove_recooked(plan, source);
    return false;
  }
  return true;
}

/// The order origins are removed in: stamps first, so nothing certifies a
/// half-removed set, and sidecars last, so an identity outlives its file.
int removal_rank(const fs::path &file) {
  if (has_suffix(file, content::kCookStampSuffix)) {
    return 0;
  }
  return content::is_asset_sidecar_path(file.string().c_str()) ? 2 : 1;
}

/// Removes `origin`, a file or an emptied folder; one already gone is as
/// good. One that was saved during the move stays, since only it holds
/// what was saved. False, naming it, when it is still there.
bool remove_origin(const fs::path &origin, bool savedSince) {
  std::error_code ec{};
  if (savedSince) {
    std::fprintf(stderr,
                 "error: moved, but %s was saved meanwhile, so it stays\n",
                 origin.string().c_str());
    return false;
  }
  fs::remove(origin, ec);
  if (ec) {
    std::fprintf(stderr, "error: moved, but could not remove %s\n",
                 origin.string().c_str());
  }
  return !ec;
}

/// Whether the origin of `file` was written after it was read.
bool saved_since(const CopiedFile &file) {
  const std::optional<fs::file_time_type> now = write_time(file.from);
  return now.has_value() && file.modified.has_value() &&
         (*now != *file.modified);
}

/// Removes the origins and the retired cooked files of one removal_rank.
bool remove_ranked(const MovePlan &plan, const Written &written, int rank) {
  bool complete = true;
  for (const fs::path &file : plan.retired) {
    if (removal_rank(file) == rank) {
      complete = remove_origin(file, false) && complete;
    }
  }
  for (const CopiedFile &file : written.files) {
    if (removal_rank(file.from) == rank) {
      complete = remove_origin(file.from, saved_since(file)) && complete;
    }
  }
  return complete;
}

/// Removes every origin and every cooked file a rename retired; false,
/// naming each, when some remain.
bool remove_origins(const MovePlan &plan, const Written &written) {
  bool complete = remove_ranked(plan, written, 0);
  complete = remove_ranked(plan, written, 1) && complete;
  for (const RecordedDocument &document : plan.retiredDocuments) {
    complete = remove_origin(document.path, document_was_changed(document)) &&
               complete;
  }
  complete = remove_ranked(plan, written, 2) && complete;
  for (auto it = plan.originDirectories.rbegin();
       it != plan.originDirectories.rend(); ++it) {
    complete = remove_origin(*it, false) && complete;
  }
  return complete;
}

/// True when `flag` is one of the cook's shader toolchain flags, which a
/// rename passes to its recook.
bool is_toolchain_flag(const char *flag) {
  for (const char *known :
       {"--shaderc", "--shader-include", "--engine-shaders", "--profiles"}) {
    if (std::strcmp(flag, known) == 0) {
      return true;
    }
  }
  return false;
}

/// Reads `--move <from> <to> [--root <dir>]` and the toolchain flags,
/// each with its value, into `cookFlags`; false on any other shape.
bool parse_move_arguments(int argc, char **argv, fs::path *from, fs::path *to,
                          fs::path *root, std::vector<char *> *cookFlags) {
  int at = 1;
  while ((at < argc) && (std::strcmp(argv[at], "--move") != 0)) {
    ++at;
  }
  if ((at + 2) >= argc) {
    return false;
  }
  *from = fs::path(normal(argv[at + 1]));
  *to = fs::path(normal(argv[at + 2]));
  if (from->filename().empty()) {
    *from = from->parent_path();
  }
  if (to->filename().empty()) {
    *to = to->parent_path();
  }
  *root = from->parent_path();
  for (int i = at + 3; i < argc; i += 2) {
    if ((i + 1) >= argc) {
      return false;
    }
    if (is_toolchain_flag(argv[i])) {
      cookFlags->insert(cookFlags->end(), {argv[i], argv[i + 1]});
    } else if (std::strcmp(argv[i], "--root") == 0) {
      *root = fs::path(normal(argv[i + 1]));
    } else {
      return false;
    }
  }
  return true;
}

} // namespace

int run_asset_move(int argc, char **argv) {
  fs::path from{};
  fs::path to{};
  fs::path root{};
  std::vector<char *> cookFlags{};
  if (!parse_move_arguments(argc, argv, &from, &to, &root, &cookFlags)) {
    std::fprintf(stderr, "usage: asset_packer --move <from> <to> "
                         "[--root <dir>] [<a surface's toolchain flags>]\n");
    return kMoveUsage;
  }
  MovePlan plan{};
  if (!build_plan(&plan, from, to, root)) {
    std::fprintf(stderr, "error: refused to move %s: %s\n",
                 from.string().c_str(), plan.refusal.c_str());
    return kMoveRefused;
  }
  Written written{};
  if (!copy_all(plan, &written)) {
    return kMoveCopyFailed;
  }
  if (!recook_renamed(plan, to, argv[0], cookFlags)) {
    roll_back(written);
    return kMoveCookFailed;
  }
  if (!remove_origins(plan, written)) {
    return kMoveCleanupIncomplete;
  }
  if (from.filename() != to.filename()) {
    std::printf("renamed %s -> %s (%zu files, %zu cooked again)\n",
                from.string().c_str(), to.string().c_str(), plan.files.size(),
                plan.recooks.size());
    return 0;
  }
  std::printf("moved %s -> %s (%zu files, no recook)\n", from.string().c_str(),
              to.string().c_str(), plan.files.size());
  return 0;
}

} // namespace engine::tools
