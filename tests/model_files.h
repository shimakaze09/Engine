// Finds, renames and copies what is named after one model in a folder, as its
// author does with a selection in a file manager: the model, its sidecar, what
// it was cooked to, and the stamp of that, whose text stays as it is.

#pragma once

#include <filesystem>
#include <string>
#include <system_error>
#include <vector>

namespace engine::tests {

/// The names of the files in `folder` that start with `stem` and a dot.
inline std::vector<std::string>
files_named_after(const std::filesystem::path &folder,
                  const std::string &stem) {
  std::error_code ec{};
  std::vector<std::string> names{};
  for (const std::filesystem::directory_entry &file :
       std::filesystem::directory_iterator(folder, ec)) {
    const std::string name = file.path().filename().string();
    if (name.starts_with(stem + ".")) {
      names.push_back(name);
    }
  }
  return names;
}

/// Gives each of those in `folder` the name `to` in place of `from`. False
/// when there is none, or one cannot be renamed.
inline bool rename_files_named_after(const std::filesystem::path &folder,
                                     const std::string &from,
                                     const std::string &to) {
  std::error_code ec{};
  const std::vector<std::string> names = files_named_after(folder, from);
  for (const std::string &name : names) {
    std::filesystem::rename(folder / name,
                            folder / (to + name.substr(from.size())), ec);
    if (ec) {
      return false;
    }
  }
  return !names.empty();
}

/// Copies each of those in `folder` to the name `to` beside it. False when
/// there is none, or one cannot be copied, as where `to` has it already.
inline bool copy_files_named_after(const std::filesystem::path &folder,
                                   const std::string &from,
                                   const std::string &to) {
  std::error_code ec{};
  const std::vector<std::string> names = files_named_after(folder, from);
  for (const std::string &name : names) {
    std::filesystem::copy_file(folder / name,
                               folder / (to + name.substr(from.size())), ec);
    if (ec) {
      return false;
    }
  }
  return !names.empty();
}

} // namespace engine::tests
