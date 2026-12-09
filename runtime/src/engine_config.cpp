// Holds the active configuration the bootstrap installs and every runtime
// and editor system reads.

#include "engine/engine_config.h"

#include "engine_config_storage.h"

namespace engine {

EngineConfig &active_config_storage() noexcept {
  static EngineConfig config{};
  return config;
}

const EngineConfig &active_config() noexcept { return active_config_storage(); }

bool has_open_project() noexcept {
  const EngineConfig &config = active_config_storage();
  return (config.assetRoot != nullptr) && (config.assetRoot[0] != '\0');
}

} // namespace engine
