// The system's folder for temporary files, for the suites that need one
// outside the project they run in.

#pragma once

#include <cstddef>
#include <filesystem>
#include <string>
#include <system_error>

#include "engine/core/string_util.h"

namespace engine::tests {

/// Writes the folder's path with '/' separators and none at its end. False
/// when the system names none or it does not fit.
inline bool temp_dir(char *out, std::size_t capacity) noexcept {
  std::error_code ec{};
  const std::filesystem::path folder = std::filesystem::temp_directory_path(ec);
  if (ec) {
    return false;
  }
  std::string path = folder.generic_string();
  while ((path.size() > 1U) && (path.back() == '/')) {
    path.pop_back();
  }
  return core::copy_string_strict(out, capacity, path.c_str());
}

} // namespace engine::tests
