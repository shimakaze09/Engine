// Reads the editor's stored preferences as the layout file gets them, for
// the suites that check what a session writes and what the next one reads.

#pragma once

#include "imgui.h"

#include <cstddef>
#include <string>

namespace engine::tests {

/// The preferences' section of the layout file that the current ImGui
/// context would store now, from its heading to the blank line that ends it;
/// empty when the store is not registered with that context.
inline std::string stored_preferences() {
  std::size_t size = 0U;
  const char *file = ImGui::SaveIniSettingsToMemory(&size);
  const std::string text(file, size);
  const std::size_t start = text.find("[EnginePreferences][Editor]\n");
  if (start == std::string::npos) {
    return std::string();
  }
  const std::size_t end = text.find("\n\n", start);
  return (end == std::string::npos) ? text.substr(start)
                                    : text.substr(start, end + 2U - start);
}

} // namespace engine::tests
