// Implements the reading of a renamed cook's stamp and records, declared in
// cook_stamp_names.h, by what the names they give have in common and which of
// them have a file.

#include "engine/content/cook_stamp_names.h"

#include <algorithm>
#include <cstddef>
#include <filesystem>
#include <initializer_list>
#include <string>
#include <string_view>
#include <system_error>

#include "engine/content/asset_identity.h"
#include "engine/content/asset_sidecar.h"
#include "engine/content/asset_type_table.h"
#include "engine/content/cook_contract.h"
#include "engine/core/file_read.h"
#include "engine/core/hash.h"
#include "engine/core/nothrow_buffer.h"
#include "engine/core/string_util.h"
#include "engine/core/vfs.h"

namespace engine::content {
namespace {

/// Cuts the next line off the front of `text`, its line end left out.
std::string_view take_line(std::string_view *text) noexcept {
  const std::size_t end = std::min(text->find('\n'), text->size());
  std::string_view line = text->substr(0U, end);
  text->remove_prefix(std::min(end + 1U, text->size()));
  if (line.ends_with('\r')) {
    line.remove_suffix(1U);
  }
  return line;
}

/// The path of the output `line` lists, "OUTPUT <16 hex digits> <path>" or
/// "ASSET <16 hex digits> <path>"; empty for any other line.
std::string_view listed_output(std::string_view line) noexcept {
  for (const std::string_view key : {"OUTPUT ", "ASSET "}) {
    const std::size_t pathAt = key.size() + core::kHexU64Digits + 1U;
    if (line.starts_with(key) && (line.size() > pathAt) &&
        (line[pathAt - 1U] == ' ')) {
      return line.substr(pathAt);
    }
  }
  return {};
}

/// Where the file name of `path`, whose separators are '/', begins.
std::size_t file_name_at(std::string_view path) noexcept {
  const std::size_t slash = path.rfind('/');
  return (slash == std::string_view::npos) ? 0U : (slash + 1U);
}

/// Where the suffix of the file name `name` begins, its dot included; its
/// length for a name without one.
std::size_t suffix_at(std::string_view name) noexcept {
  return std::min(name.rfind('.'), name.size());
}

/// The one of the outputs `stampText` lists that the others are named after:
/// it has `suffix`, as the output beside the stamp does, and any other that has
/// it too has a name of its own before that, so a longer one. Empty when none
/// has it.
std::string_view primary_output(std::string_view stampText,
                                std::string_view suffix) noexcept {
  std::string_view primary{};
  while (!stampText.empty()) {
    const std::string_view path = listed_output(take_line(&stampText));
    if (path.ends_with(suffix) && (file_name_at(path) == 0U) &&
        (primary.empty() || (path.size() < primary.size()))) {
      primary = path;
    }
  }
  return primary;
}

/// Whether every output `stampText` lists has a name that starts with `stem`
/// and a dot.
bool all_named_after(std::string_view stem,
                     std::string_view stampText) noexcept {
  while (!stampText.empty()) {
    const std::string_view path = listed_output(take_line(&stampText));
    if (!path.empty() &&
        cooked_sub_name(stem, path.substr(file_name_at(path))).empty()) {
      return false;
    }
  }
  return true;
}

/// Whether `listed`, a name in the folder of `output`, whose own is `name`, is
/// the same file's: spelled in other letters, where the file system folds
/// letter case.
bool is_respelled(const std::filesystem::path &output, const std::string &name,
                  std::string_view listed) {
  const std::string other(listed);
  std::error_code ec{};
  return core::equals_ignoring_case(other.c_str(), name.c_str()) &&
         std::filesystem::equivalent(output, output.parent_path() / other, ec);
}

/// Whether a cook wrote its stamp or its journal beside the output at `path`.
bool is_cooked(const std::filesystem::path &path) {
  const std::string output = path.string();
  return core::os_file_exists((output + kCookStampSuffix).c_str()) ||
         core::os_file_exists((output + kCookJournalSuffix).c_str());
}

/// What is at the path of an output.
enum class AtPath { Nothing, Output, OwnAsset };

/// What is at `path`: a file, which is an asset of its own when it is of a
/// type that gets a .meta and has one.
AtPath look_at(const std::filesystem::path &path) {
  const std::string file = path.string();
  if (!core::os_file_exists(file.c_str())) {
    return AtPath::Nothing;
  }
  char sidecar[1024] = {};
  const bool own = classify_asset_path(file.c_str()).source &&
                   asset_sidecar_path(file.c_str(), sidecar, sizeof(sidecar)) &&
                   core::os_file_exists(sidecar);
  return own ? AtPath::OwnAsset : AtPath::Output;
}

} // namespace

StampedNames::StampedNames(const std::filesystem::path &output,
                           std::string_view stampText) {
  const std::string name = output.filename().string();
  const std::string_view stem =
      std::string_view(name).substr(0U, suffix_at(name));
  if (stem.size() == name.size()) {
    return;
  }
  const std::string_view primary =
      primary_output(stampText, std::string_view(name).substr(stem.size()));
  const std::string_view listed = primary.substr(0U, suffix_at(primary));
  if (!listed.empty() && (listed != stem) &&
      all_named_after(listed, stampText) &&
      !is_respelled(output, name, primary)) {
    m_listed = listed;
    m_now = stem;
    m_folder = output.parent_path();
    m_listedTaken = is_cooked(m_folder / std::string(primary));
  }
}

std::string StampedNames::now(std::string_view listed) const {
  if (!renamed()) {
    return std::string(listed);
  }
  const std::size_t name = file_name_at(listed);
  const std::string_view subName =
      cooked_sub_name(m_listed, listed.substr(name));
  if (subName.empty()) {
    return {};
  }
  std::string path(listed.substr(0U, name));
  path.append(m_now).append(1U, '.').append(subName);
  return path;
}

std::string StampedNames::find(std::string_view listed) const {
  std::string current = now(listed);
  if (!renamed() || current.empty()) {
    return current;
  }
  const AtPath there = look_at(m_folder / current);
  if ((there != AtPath::Output) && left_behind(listed)) {
    return std::string(listed);
  }
  return (there == AtPath::OwnAsset) ? std::string{} : current;
}

bool StampedNames::left_behind(std::string_view listed) const {
  // Where the new name starts with the old one, or the other way round, a
  // listed name may be what another of the outputs is called now.
  return !m_listedTaken &&
         cooked_sub_name(m_now, listed.substr(file_name_at(listed))).empty() &&
         (look_at(m_folder / std::string(listed)) == AtPath::Output);
}

StampedNames read_stamped_names(const std::filesystem::path &output) {
  core::NothrowBuffer<char> text{};
  std::size_t size = 0U;
  const bool read =
      core::read_whole_file((output.string() + kCookStampSuffix).c_str(), &text,
                            &size) == core::FileReadResult::Ok;
  return StampedNames(output, read ? std::string_view(text.data(), size)
                                   : std::string_view{});
}

std::string source_now(const RecordedNames &recorded,
                       const std::filesystem::path &output) {
  const std::size_t fileAt = file_name_at(recorded.source);
  const std::string_view file = recorded.source.substr(fileAt);
  const std::string_view stem = file.substr(0U, suffix_at(file));
  const std::string_view subName = cooked_sub_name(stem, recorded.output);
  if (subName.empty()) {
    return std::string(recorded.source);
  }
  // What stands before the sub-name and its dot is what the source's stem has
  // become.
  const std::string name = output.filename().string();
  const std::string_view now = std::string_view(name).substr(
      0U, name.size() - std::min(name.size(), subName.size() + 1U));
  if (cooked_sub_name(now, name) != subName) {
    return {};
  }
  std::string path(recorded.source.substr(0U, fileAt));
  path.append(now).append(file.substr(stem.size()));
  return path;
}

} // namespace engine::content
