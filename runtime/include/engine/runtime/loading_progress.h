// The stages a run reports between its window opening and its first
// frame, so an editor can show a loading screen while a project opens:
// what each stage is called and how far through the load it begins. The
// editor bridge's present_loading_stage hands one to the editor.

#pragma once

#include <cstdint>

namespace engine::runtime {

/// A stage of opening a run, in the order bootstrap and the pipeline reach
/// them. Each is reported as it begins. The last, Scene, begins just before
/// the first frame, which loads the startup scene and has the device build
/// the pipelines that frame draws with: the longest stage of most loads.
enum class LoadingStage : std::uint8_t {
  Audio,
  Assets,
  Materials,
  Scene,
};

/// The stage as a loading screen names it ("Indexing assets"). Never null;
/// a value outside the enum names nothing and reads "Loading". Any thread.
const char *loading_stage_text(LoadingStage stage) noexcept;

/// How far through the load `stage` begins, from 0 to 1. The fractions are
/// fixed, rising with each stage, and below 1, since the first frame ends
/// the load. Any thread.
float loading_stage_fraction(LoadingStage stage) noexcept;

} // namespace engine::runtime
