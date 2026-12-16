// Names the loading stages and places each on the load's progress.

#include "engine/runtime/loading_progress.h"

namespace engine::runtime {

const char *loading_stage_text(LoadingStage stage) noexcept {
  switch (stage) {
  case LoadingStage::Audio:
    return "Starting audio";
  case LoadingStage::Assets:
    return "Indexing assets";
  case LoadingStage::Materials:
    return "Loading materials";
  case LoadingStage::Scene:
    return "Opening the scene";
  }
  return "Loading";
}

float loading_stage_fraction(LoadingStage stage) noexcept {
  // The first frame, which follows Scene, takes the most time: it loads the
  // scene and has the device build every pipeline it draws with.
  switch (stage) {
  case LoadingStage::Audio:
    return 0.1F;
  case LoadingStage::Assets:
    return 0.2F;
  case LoadingStage::Materials:
    return 0.35F;
  case LoadingStage::Scene:
    return 0.5F;
  }
  return 0.0F;
}

} // namespace engine::runtime
