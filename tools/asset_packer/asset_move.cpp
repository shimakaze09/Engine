// Implements `asset_packer --move` (asset_move.h): plans the files a move
// carries, refuses one that would leave a cook stamp and a dependency it
// names relatively on different sides, then copies every file, recooks a
// renamed source under its new name, and removes the origin only once the
// destination is whole.

#include "asset_move.h"

#include <cstdint>
#include <cstdio>
#include <cstring>
#include <filesystem>
#include <fstream>
#include <set>
#include <string>
#include <system_error>
#include <utility>
#include <vector>

#include "engine/content/asset_sidecar.h"
#include "engine/content/cook_contract.h"
#include "engine/core/atomic_file.h"
#include "packer_shared.h"

namespace engine::tools {
namespace {

namespace fs = std::filesystem;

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
  /// new name and its stamp: none exists before, so a failed cook removes
  /// them.
  std::vector<fs::path> expected{};
};

/// Every file a move carries, origin to destination, and the directories
/// it creates and empties.
struct MovePlan final {
  std::vector<std::pair<fs::path, fs::path>> files{};
  /// Normalized origins, to find whether a file is carried.
  std::set<std::string> carried{};
  /// Origin directories of a folder move, parents first.
  std::vector<fs::path> originDirectories{};
  /// A rename's cooks under the new name, and the old cooked sets it
  /// removes once they succeed.
  std::vector<RenamedCook> recooks{};
  std::vector<fs::path> retired{};
  /// The diagnostic of a refusal.
  std::string refusal{};
};

/// Adds `from` to the plan when it is a file not yet in it.
void plan_file(MovePlan *plan, const fs::path &from, const fs::path &to) {
  std::error_code ec{};
  if (!fs::is_regular_file(from, ec) ||
      !plan->carried.insert(normal(from)).second) {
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

/// The SOURCE_GUID a stamp records, as text; empty when it records none.
std::string stamp_source_guid(const fs::path &stampPath) {
  std::ifstream stamp(stampPath, std::ios::binary);
  std::string line{};
  const std::string key = "SOURCE_GUID ";
  while (std::getline(stamp, line)) {
    if (line.compare(0U, key.size(), key) == 0) {
      std::string guid = line.substr(key.size());
      while (!guid.empty() && ((guid.back() == '\r') || (guid.back() == ' '))) {
        guid.pop_back();
      }
      return guid;
    }
  }
  return std::string{};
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
  const fs::path thumbs(".thumbnails");
  for (const char *suffix : {".png", ".checksum"}) {
    plan_file(plan, fromDir / thumbs / (name + suffix),
              toDir / thumbs / (toName + suffix));
  }
}

/// True when `file` is a sidecar, a cook stamp or an output a stamp beside
/// it lists: each moves only with its source.
bool is_carried_by_a_source(const fs::path &file) {
  if (content::is_asset_sidecar_path(file.string().c_str()) ||
      has_suffix(file, content::kCookStampSuffix)) {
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

/// Writes `from`'s sidecar GUID as text to `guid`, empty when it has no
/// sidecar: a file with none (a glTF's buffer) has no identity and so no
/// cooked set. Refused when the sidecar cannot be read, since its cooked
/// set cannot be told apart.
bool read_source_guid(MovePlan *plan, const fs::path &from, std::string *guid) {
  content::AssetSidecar sidecar{};
  char text[content::kAssetGuidTextLength + 1U] = {};
  const content::SidecarReadResult read =
      content::read_asset_sidecar(from.string().c_str(), &sidecar);
  if (read == content::SidecarReadResult::Absent) {
    guid->clear();
    return true;
  }
  if ((read != content::SidecarReadResult::Ok) ||
      !content::format_asset_guid(sidecar.guid, text, sizeof(text))) {
    plan->refusal = from.generic_string() + ".meta cannot be read";
    return false;
  }
  *guid = text;
  return true;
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

/// Adds the stamps beside `from` that its GUID produced, each with every
/// output it lists and the parts its cook read.
bool plan_cooked_sets(MovePlan *plan, const fs::path &from,
                      const fs::path &toDir) {
  std::string guid{};
  if (!read_source_guid(plan, from, &guid) || guid.empty()) {
    return plan->refusal.empty();
  }
  const fs::path fromDir = from.parent_path();
  for (const fs::path &stamp : stamps_in(fromDir)) {
    StampFiles named{};
    if (stamp_source_guid(stamp) != guid) {
      continue;
    }
    if (!read_source_stamp(plan, stamp, from, &named)) {
      return false;
    }
    for (const OutputRecord &output : named.outputs) {
      const fs::path relative =
          fs::path(output.path).lexically_relative(fromDir);
      plan_file(plan, output.path, toDir / relative);
    }
    plan_read_parts(plan, named, fromDir, toDir);
    plan_file(plan, stamp, toDir / stamp.filename());
  }
  return true;
}

/// `path` with its name's leading `fromStem` replaced by `toStem`: how a
/// cooked output is named after a renamed source. Empty when the name is
/// not the stem and a suffix, so the output is not named after it.
fs::path renamed_output(const fs::path &path, const std::string &fromStem,
                        const std::string &toStem) {
  const std::string name = path.filename().string();
  if ((name.size() <= fromStem.size()) ||
      (name.compare(0U, fromStem.size(), fromStem) != 0) ||
      (name[fromStem.size()] != '.')) {
    return fs::path{};
  }
  return path.parent_path() / (toStem + name.substr(fromStem.size()));
}

/// Plans one cooked set of a renamed source: its cook under the new name,
/// and the old outputs and stamp retired once that succeeds.
bool plan_renamed_cook(MovePlan *plan, const fs::path &stamp,
                       const StampFiles &named, const fs::path &from,
                       const fs::path &to) {
  const std::string fromStem = from.stem().string();
  const std::string toStem = to.stem().string();
  std::string output = stamp.string();
  output.resize(output.size() - std::strlen(content::kCookStampSuffix));
  RenamedCook cook{};
  cook.output = renamed_output(fs::path(output), fromStem, toStem);
  cook.expected.emplace_back(cook.output.string() + content::kCookStampSuffix);
  bool named_after = !cook.output.empty();
  for (const OutputRecord &file : named.outputs) {
    const fs::path renamed = renamed_output(file.path, fromStem, toStem);
    named_after = named_after && !renamed.empty();
    cook.expected.push_back(renamed);
    plan->retired.emplace_back(file.path);
  }
  if (!named_after) {
    plan->refusal = stamp.generic_string() +
                    " lists an output not named "
                    "after " +
                    from.filename().generic_string() +
                    "; reimport it before renaming it";
    return false;
  }
  plan->retired.push_back(stamp);
  plan->recooks.push_back(std::move(cook));
  return true;
}

/// Plans the cooks a rename makes: one per stamp beside `from` that its
/// GUID produced, as a move carries them.
bool plan_renamed_cooks(MovePlan *plan, const fs::path &from,
                        const fs::path &to) {
  std::string guid{};
  if (!read_source_guid(plan, from, &guid) || guid.empty()) {
    return plan->refusal.empty();
  }
  for (const fs::path &stamp : stamps_in(from.parent_path())) {
    StampFiles named{};
    if (stamp_source_guid(stamp) != guid) {
      continue;
    }
    if (!read_source_stamp(plan, stamp, from, &named) ||
        !plan_renamed_cook(plan, stamp, named, from, to)) {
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
  return true;
}

/// True when the stamp records `dependency` relatively: anything on the
/// stamp's own volume, which the move would leave naming the wrong file.
bool named_relatively(const fs::path &stamp, const std::string &dependency) {
  std::error_code ec{};
  return fs::absolute(stamp, ec).root_name() ==
         fs::absolute(fs::path(dependency), ec).root_name();
}

/// Refuses the plan when a stamp under `root` and a dependency it names
/// relatively end up on different sides of the move.
bool check_dependencies(MovePlan *plan, const fs::path &root) {
  std::error_code ec{};
  for (fs::recursive_directory_iterator it(root, ec), end; !ec && (it != end);
       it.increment(ec)) {
    StampFiles named{};
    if (!has_suffix(it->path(), content::kCookStampSuffix) ||
        !read_stamp_files(it->path(), &named)) {
      continue;
    }
    const bool stampMoves = plan->carried.count(normal(it->path())) != 0U;
    for (const DependencyDigest &dependency : named.dependencies) {
      const bool dependencyMoves =
          plan->carried.count(normal(dependency.path)) != 0U;
      if ((stampMoves != dependencyMoves) &&
          named_relatively(it->path(), dependency.path)) {
        plan->refusal = it->path().generic_string() + " names " +
                        fs::path(dependency.path).generic_string() +
                        " relative to itself, and only one of them would "
                        "move; move them together";
        return false;
      }
    }
  }
  return true;
}

/// Refuses a destination that exists, or whose folder does not.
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
  for (const auto &[from, destination] : plan->files) {
    written.push_back(destination);
  }
  for (const RenamedCook &cook : plan->recooks) {
    written.insert(written.end(), cook.expected.begin(), cook.expected.end());
  }
  for (const fs::path &destination : written) {
    if (fs::exists(destination, ec)) {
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

bool copy_file_atomically(const fs::path &from, const fs::path &to) {
  std::ifstream in(from, std::ios::binary | std::ios::ate);
  const std::streamoff size = in ? static_cast<std::streamoff>(in.tellg()) : -1;
  if (size < 0) {
    return false;
  }
  std::vector<char> bytes(static_cast<std::size_t>(size));
  in.seekg(0);
  if (!in.read(bytes.data(), size) || (in.gcount() != size)) {
    return false;
  }
  static const char kEmpty = '\0';
  if (!core::atomic_write_file(to.generic_string().c_str(),
                               bytes.empty() ? &kEmpty : bytes.data(),
                               bytes.size())) {
    return false;
  }
  // The copy keeps the file's modification time, as mv does, so a running
  // editor's hot-reload polls, which watch it, see nothing to reload. A
  // time that cannot be kept costs one reload of the same bytes.
  std::error_code ec{};
  const fs::file_time_type modified = fs::last_write_time(from, ec);
  if (!ec) {
    fs::last_write_time(to, modified, ec);
  }
  return true;
}

/// What the copy phase created, for a rollback.
struct Written final {
  std::vector<fs::path> files{};
  std::vector<fs::path> directories{};
};

void roll_back(const Written &written) {
  std::error_code ec{};
  for (auto it = written.files.rbegin(); it != written.files.rend(); ++it) {
    fs::remove(*it, ec);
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
    if (!make_parents(to, written) || !copy_file_atomically(from, to)) {
      std::fprintf(stderr, "error: could not copy %s to %s; nothing moved\n",
                   from.string().c_str(), to.string().c_str());
      roll_back(*written);
      return false;
    }
    written->files.push_back(to);
  }
  return true;
}

/// Cooks the renamed source `to` once per cooked set it had, through the
/// same cook the command line runs; on a failure removes what the cooks
/// wrote, each a path that did not exist before (check_destinations).
bool recook_renamed(const MovePlan &plan, const fs::path &to, char *program) {
  std::string source = to.string();
  for (const RenamedCook &cook : plan.recooks) {
    std::string output = cook.output.string();
    char *args[] = {program, source.data(), output.data(), nullptr};
    if (run_cook(3, args) == 0) {
      continue;
    }
    std::fprintf(stderr,
                 "error: %s did not cook under its new name; "
                 "nothing was renamed\n",
                 source.c_str());
    std::error_code ec{};
    for (const RenamedCook &written : plan.recooks) {
      for (const fs::path &file : written.expected) {
        fs::remove(file, ec);
      }
    }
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

/// Removes every origin and every cooked file a rename retired; false,
/// naming each, when some remain.
bool remove_origins(const MovePlan &plan) {
  std::vector<fs::path> origins(plan.retired);
  for (const auto &[from, to] : plan.files) {
    origins.push_back(from);
  }
  bool complete = true;
  std::error_code ec{};
  for (int rank = 0; rank <= 2; ++rank) {
    for (const fs::path &from : origins) {
      if ((removal_rank(from) == rank) && !fs::remove(from, ec)) {
        std::fprintf(stderr, "error: moved, but could not remove %s\n",
                     from.string().c_str());
        complete = false;
      }
    }
  }
  for (auto it = plan.originDirectories.rbegin();
       it != plan.originDirectories.rend(); ++it) {
    if (!fs::remove(*it, ec)) {
      std::fprintf(stderr, "error: moved, but could not remove %s\n",
                   it->string().c_str());
      complete = false;
    }
  }
  return complete;
}

/// Reads `--move <from> <to> [--root <dir>]`; false on any other shape.
bool parse_move_arguments(int argc, char **argv, fs::path *from, fs::path *to,
                          fs::path *root) {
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
    if ((std::strcmp(argv[i], "--root") != 0) || ((i + 1) >= argc)) {
      return false;
    }
    *root = fs::path(normal(argv[i + 1]));
  }
  return true;
}

} // namespace

int run_asset_move(int argc, char **argv) {
  fs::path from{};
  fs::path to{};
  fs::path root{};
  if (!parse_move_arguments(argc, argv, &from, &to, &root)) {
    std::fprintf(stderr,
                 "usage: asset_packer --move <from> <to> [--root <dir>]\n");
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
  if (!recook_renamed(plan, to, argv[0])) {
    roll_back(written);
    return kMoveCookFailed;
  }
  if (!remove_origins(plan)) {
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
